/*
 * vsub.c - SilverVoice subtitle core v1.0.0 (media-exact)
 *
 * Runs inside the game process, loaded from UE4SS Lua with package.loadlib.
 * It observes Wwise's playing-id counter, asks which event each new playing id
 * belongs to, and asks GetSourcePlayPositions which media file (wem) is really
 * playing.  Subtitles are keyed by (eventId, mediaId), so random containers
 * show the line that is actually being spoken.  Some long-delay events only
 * report their source position around 20-60 seconds after the event fires;
 * unresolved candidates are polled for up to 75 seconds and are never guessed.
 * vsub_hook.c adds the Wwise position-query flag to PostEvent calls; events
 * that still produce no confirmed source are skipped and logged locally.
 *
 * Build with build.ps1, or see README.md for the manual gcc command.
 */
#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define VSUB_MAX         8192
#define VSUB_TEXT_MAX    512
#define VSUB_SHARED_VER  1u
#define VSUB_PENDING     192
#define VSUB_MAX_POS     16
#define VSUB_POS_RETRY_MS 75000u
#define VSUB_POS_MAX_ATTEMPTS 10000

#pragma pack(push, 1)
typedef struct {
    volatile LONG seq;          /* even = stable, odd = being written */
    uint32_t serial;            /* increments for every new cue */
    uint32_t version;
    uint32_t eventId;
    uint32_t displayMs;
    wchar_t  text[VSUB_TEXT_MAX];
} VsubShared;
#pragma pack(pop)

/* Wwise SDK layout: five 32-bit fields (AkUniqueID, AkUniqueID, AkTimeMs
 * (int32), AkUInt32 samplePosition, AkUInt32 updateBufferTick). */
typedef struct {
    uint32_t audioNodeID;
    uint32_t mediaID;
    int32_t  msTime;
    uint32_t samplePosition;
    uint32_t updateBufferTick;
} AkSourcePosition;

typedef struct {
    uint32_t id;
    uint32_t mediaId;
    uint32_t displayMs;
    uint8_t  langMask;          /* one bit per voice language */
    int      officialIdx;       /* 1-based row in subs_official.tsv, 0 none */
    wchar_t  text[VSUB_TEXT_MAX];
} VsubEntry;

/* Official display text is independent of the voice pack. These rows are
 * loaded from subs_official.tsv and addressed by the actual runtime
 * (eventId, mediaId), so choosing display=English while playing Japanese
 * never changes voice matching. Missing rows fall back to the reviewed
 * Chinese listening text in VsubEntry.text. */
typedef struct {
    uint32_t id;
    uint32_t mediaId;
    wchar_t  ja[VSUB_TEXT_MAX];
    wchar_t  en[VSUB_TEXT_MAX];
    wchar_t  ko[VSUB_TEXT_MAX];
} VsubOfficial;

typedef struct {
    int      active;
    uint32_t playingID;
    uint32_t eventId;
    DWORD    startTick;
    DWORD    lastPollTick;
    int      attempts;
    int      mismatch;
    int32_t  lastRc;
    uint32_t lastCount;
    uint32_t posN;
    AkSourcePosition pos[8];
    int32_t  altRc;       /* GetSourcePlayPosition(playingID, &ms, true) */
    int32_t  altRcFalse;  /* same, with the flag query set to false */
    int32_t  altMs;
    int32_t  posRcFalse;  /* GetSourcePlayPositions(..., false) */
    uint32_t posCntFalse;
    int      posUsedFalse;/* published positions came from the false query */
    int32_t  sbRc;        /* GetSourceStreamBuffering diagnostic */
    float    sbBuffered;
    bool     sbBuffering;
} VsubPending;

typedef uint32_t (*FnEventFromPlaying)(uint32_t);
typedef int32_t  (*FnGetSourcePlayPositions)(uint32_t, AkSourcePosition*, uint32_t*, bool);
typedef int32_t  (*FnGetSourcePlayPosition)(uint32_t, int32_t*, bool);
typedef int32_t  (*FnGetSourceStreamBuffering)(uint32_t, float*, bool*);

/* vsub_hook.c: 只给 PostEvent 的 flags 增加位置查询位，不改其它行为。 */
extern int vsub_hooks_install(void);
extern int vsub_hooks_ok(void);
extern int vsub_hook_lookup(uint32_t playingID, int* slot, int* origFlags, int* hookedFlags);
extern volatile LONG g_hook_calls;
extern volatile LONG g_hook_fail_calls;
extern volatile LONG g_hook_last_orig_flags;
extern volatile LONG g_hook_last_flags;
extern int g_hook_init_rc;
extern int g_hook_install_rc;
extern int g_hook_create[4];
extern int g_hook_enabled[4];

static HMODULE g_self;
static VsubEntry g_entries[VSUB_MAX];
static int g_entry_n;
static VsubOfficial g_official[VSUB_MAX];
static int g_official_n;
static VsubShared* g_shared;
static HANDLE g_mapping;
static FnEventFromPlaying g_event_from_playing;
static FnGetSourcePlayPositions g_get_positions;
static FnGetSourcePlayPosition g_get_position;
static FnGetSourceStreamBuffering g_get_buffering;
static const volatile uint32_t* g_counter;
static wchar_t g_dir[MAX_PATH];
static volatile LONG g_started;
static volatile LONG g_stop;
static uint32_t g_serial;
static VsubPending g_pending[VSUB_PENDING];

static volatile LONG g_captures;
static volatile LONG g_media_captures;
static volatile LONG g_fallback_captures;
static volatile LONG g_unresolved;
static volatile LONG g_candidates;
static volatile LONG g_mismatches;
static volatile LONG g_poll_ticks;
static volatile uint32_t g_last_playing;
static volatile uint32_t g_last_event;
static volatile uint32_t g_last_media;
static volatile uint32_t g_last_node;
static volatile LONG g_last_rc;
static volatile LONG g_last_count;
static volatile LONG g_pending_count;
static volatile LONG g_best_count;
/* Enabled voice-language bits: 1 ja, 2 zh, 4 en, 8 ko. Reloaded live from
 * settings.ini so the switches in the settings panel take effect immediately. */
static volatile LONG g_lang_mask = 15;
/* Display-language bit: 1 ja, 2 zh, 4 en, 8 ko. Independent from the voice
 * mask above. Default: Chinese reviewed listening text. */
static volatile LONG g_display_lang = 2;
static DWORD g_overlay_pid;
static DWORD g_overlay_err;
static int g_counter_ok;
static int g_query_ok;
static int g_pos_ok;
static wchar_t g_shared_name[128];
static void* g_engine_addr;
static int g_engine_ok;
typedef uint64_t (*FnGameObjectFromPlaying)(uint32_t);
typedef int32_t (*FnPlayingIDsFromGameObject)(uint64_t, uint32_t*, uint32_t*);
static FnGameObjectFromPlaying g_go_from_playing;
static FnPlayingIDsFromGameObject g_ids_from_go;
static void dir_file(wchar_t* path, const wchar_t* name);

/* Diagnostic only: the engine's active-voice table, as used by the internal
 * source-position resolver at RVA 0x8bc9f50. Never writes game memory. */
static void dump_engine(const char* why, uint32_t cand, uint32_t ev)
{
    wchar_t path[MAX_PATH];
    FILE* f;
    uintptr_t engine = 0, base = 0;
    uint32_t count = 0, i;
    if (!g_engine_ok || !g_engine_addr) return;
    memcpy(&engine, g_engine_addr, sizeof(engine));
    dir_file(path, L"vsub_engine.txt");
    f = _wfopen(path, L"a");
    if (!f) return;
    fprintf(f, "tick=%lu why=%s engine=%p cand=%u ev=%u\n", (unsigned long)GetTickCount(), why,
        (void*)engine, (unsigned long)cand, (unsigned long)ev);
    if (engine) {
        memcpy(&base, (void*)engine, sizeof(base));
        memcpy(&count, (void*)(engine + 8), sizeof(count));
        fprintf(f, "  base=%p count=%u\n", (void*)base, (unsigned long)count);
        if (base && count <= 256) {
            for (i = 0; i < count; i++) {
                unsigned char* e = (unsigned char*)base + (size_t)i * 0x30u;
                uint32_t id = 0, d24 = 0, d28 = 0, d2c = 0, d18 = 0, d1c = 0, d20 = 0;
                memcpy(&id, e, 4); memcpy(&d18, e + 0x18, 4); memcpy(&d1c, e + 0x1c, 4);
                memcpy(&d20, e + 0x20, 4); memcpy(&d24, e + 0x24, 4);
                memcpy(&d28, e + 0x28, 4); memcpy(&d2c, e + 0x2c, 4);
                if (count <= 24 || i < 8 || (cand && id == cand))
                    fprintf(f, "  [%u] id=%lu +18=%lu +1c=%lu +20=%lu +24=%lu +28=%lu +2c=%lu\n",
                        i, (unsigned long)id, (unsigned long)d18, (unsigned long)d1c,
                        (unsigned long)d20, (unsigned long)d24, (unsigned long)d28, (unsigned long)d2c);
            }
        }
    }
    if (cand && g_go_from_playing) {
        uint64_t go = g_go_from_playing(cand);
        fprintf(f, "  go_from_playing(%u)=0x%llx\n", (unsigned long)cand, (unsigned long long)go);
        if (go && g_ids_from_go) {
            uint32_t ids[64];
            uint32_t n = 64;
            int32_t rc;
            memset(ids, 0, sizeof(ids));
            rc = g_ids_from_go(go, &n, ids);
            fprintf(f, "  ids_from_go rc=%ld count=%lu", (long)rc, (unsigned long)n);
            if (rc == 1 && n <= 64) {
                for (i = 0; i < n; i++) fprintf(f, " %lu", (unsigned long)ids[i]);
            }
            fprintf(f, "\n");
        }
    }
    fclose(f);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) g_self = h;
    return TRUE;
}

static void dir_from_module(void)
{
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(g_self, path, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        while (n > 0 && path[n - 1] != L'\\') n--;
        if (n > 0) { path[n] = 0; lstrcpynW(g_dir, path, MAX_PATH); }
    }
    if (!g_dir[0]) lstrcpynW(g_dir, L".\\", MAX_PATH);
}

static void dir_file(wchar_t* path, const wchar_t* name)
{
    lstrcpynW(path, g_dir, MAX_PATH - 64);
    lstrcatW(path, name);
}

static void timestamp(char* out, size_t n)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    _snprintf(out, n, "%02u:%02u:%02u.%03u",
        (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond, (unsigned)st.wMilliseconds);
    out[n - 1] = 0;
}

static void append_line(const wchar_t* name, const char* text)
{
    wchar_t path[MAX_PATH];
    HANDLE h;
    DWORD wrote = 0;
    dir_file(path, name);
    h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    (void)WriteFile(h, text, (DWORD)strlen(text), &wrote, NULL);
    CloseHandle(h);
}

static void reset_log(const wchar_t* name, const char* header)
{
    wchar_t path[MAX_PATH];
    HANDLE h;
    DWORD wrote = 0;
    dir_file(path, name);
    h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    (void)WriteFile(h, header, (DWORD)strlen(header), &wrote, NULL);
    CloseHandle(h);
}

static void write_status(const char* note)
{
    wchar_t path[MAX_PATH];
    char buf[4096];
    int n;
    HANDLE h;
    DWORD wrote = 0;
    dir_file(path, L"vsub_status.txt");
    n = snprintf(buf, sizeof(buf),
"SilverVoice subtitle core v15 (four voice languages + independent display language)\r\n"
        "entries=%d official_rows=%d voice_lang_mask=%ld display_lang=%ld (ja=1 zh=2 en=4 ko=8)\r\n"
        "captures=%ld media_captures=%ld fallback_captures=%ld unresolved=%ld\r\n"
        "candidates=%ld mismatches=%ld pending=%ld poll_ticks=%ld\r\n"
        "last_playing=%lu last_event=%lu last_media=%lu last_node=%lu\r\n"
        "last_rc=%ld last_count=%ld best_count=%ld\r\n"
        "counter_ok=%d query_ok=%d pos_ok=%d\r\n"
        "hooks_ok=%d init_rc=%d install_rc=%d calls=%ld fail_calls=%ld orig_flags=%ld hooked_flags=%ld\r\n"
        "hook_create=%d,%d,%d,%d hook_enabled=%d,%d,%d,%d\r\n"
        "overlay_pid=%lu overlay_err=%lu\r\n"
        "note=%s\r\n",
        g_entry_n, g_official_n, (long)g_lang_mask, (long)g_display_lang,
        (long)g_captures, (long)g_media_captures, (long)g_fallback_captures, (long)g_unresolved,
        (long)g_candidates, (long)g_mismatches, (long)g_pending_count, (long)g_poll_ticks,
        (unsigned long)g_last_playing, (unsigned long)g_last_event,
        (unsigned long)g_last_media, (unsigned long)g_last_node,
        (long)g_last_rc, (long)g_last_count, (long)g_best_count,
        g_counter_ok, g_query_ok, g_pos_ok,
        vsub_hooks_ok(), g_hook_init_rc, g_hook_install_rc,
        (long)g_hook_calls, (long)g_hook_fail_calls,
        (long)g_hook_last_orig_flags, (long)g_hook_last_flags,
        g_hook_create[0], g_hook_create[1], g_hook_create[2], g_hook_create[3],
        g_hook_enabled[0], g_hook_enabled[1], g_hook_enabled[2], g_hook_enabled[3],
        (unsigned long)g_overlay_pid, (unsigned long)g_overlay_err, note ? note : "");
    if (n < 0) return;
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;
    h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    (void)WriteFile(h, buf, (DWORD)n, &wrote, NULL);
    CloseHandle(h);
}

static int parse_u32(const char* s, size_t len, uint32_t* out)
{
    uint64_t v = 0;
    size_t i;
    if (len == 0) return 0;
    for (i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        v = v * 10u + (uint64_t)(s[i] - '0');
        if (v > 0xFFFFFFFFull) return 0;
    }
    *out = (uint32_t)v;
    return 1;
}

static uint8_t lang_bit(const char* s, size_t n)
{
    if (n == 2 && s[0] == 'j' && s[1] == 'a') return 1;
    if (n == 2 && s[0] == 'z' && s[1] == 'h') return 2;
    if (n == 2 && s[0] == 'e' && s[1] == 'n') return 4;
    if (n == 2 && s[0] == 'k' && s[1] == 'o') return 8;
    return 0;
}

static void load_lang_settings(void)
{
    wchar_t path[MAX_PATH];
    HANDLE h;
    DWORD size, got = 0;
    char* data;
    char* p;
    LONG mask = 15;
    LONG display = 2;
    dir_file(path, L"settings.ini");
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        InterlockedExchange(&g_lang_mask, 15);
        InterlockedExchange(&g_display_lang, 2);
        return;
    }
    size = GetFileSize(h, NULL);
    if (size == INVALID_FILE_SIZE || size > 65536u) {
        CloseHandle(h);
        InterlockedExchange(&g_lang_mask, 15);
        InterlockedExchange(&g_display_lang, 2);
        return;
    }
    data = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)size + 1u);
    if (!data) { CloseHandle(h); return; }
    (void)ReadFile(h, data, size, &got, NULL);
    CloseHandle(h);
    data[got] = 0;
    p = data;
    while (*p) {
        char* nl = strchr(p, '\n');
        char* end = nl ? nl : p + strlen(p);
        char* eq;
        uint8_t bit = 0;
        while (end > p && (end[-1] == '\r' || end[-1] == '\n')) end--;
        if (end > p && *p != '#' && (eq = memchr(p, '=', (size_t)(end - p))) != NULL) {
            size_t keyLen = (size_t)(eq - p);
            char* v = eq + 1;
            if (keyLen == 7 && memcmp(p, "lang_ja", 7) == 0) bit = 1;
            else if (keyLen == 7 && memcmp(p, "lang_zh", 7) == 0) bit = 2;
            else if (keyLen == 7 && memcmp(p, "lang_en", 7) == 0) bit = 4;
            else if (keyLen == 7 && memcmp(p, "lang_ko", 7) == 0) bit = 8;
            if (bit) {
                while (v < end && (*v == ' ' || *v == '\t')) v++;
                if (v >= end || *v != '1') mask &= ~(LONG)bit;
            } else if (keyLen == 12 && memcmp(p, "display_lang", 12) == 0) {
                while (v < end && (*v == ' ' || *v == '\t')) v++;
                if (end - v >= 2 && v[0] == 'z' && v[1] == 'h') display = 2;
                else if (end - v >= 2 && v[0] == 'j' && v[1] == 'a') display = 1;
                else if (end - v >= 2 && v[0] == 'e' && v[1] == 'n') display = 4;
                else if (end - v >= 2 && v[0] == 'k' && v[1] == 'o') display = 8;
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    HeapFree(GetProcessHeap(), 0, data);
    InterlockedExchange(&g_lang_mask, mask);
    InterlockedExchange(&g_display_lang, display);
}

/* Table format: lang <TAB> event_id <TAB> media_id(wem) <TAB> display_ms <TAB> UTF-8 text.
 * The old four-column format (without lang) is still accepted as Japanese. */
static void load_table(void)
{
    wchar_t path[MAX_PATH];
    HANDLE h;
    DWORD size, got = 0;
    char* data;
    char* p;
    g_entry_n = 0;
    dir_file(path, L"subs.tsv");
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    size = GetFileSize(h, NULL);
    if (size == INVALID_FILE_SIZE || size == 0 || size > 1024u * 1024u) { CloseHandle(h); return; }
    data = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)size + 1u);
    if (!data) { CloseHandle(h); return; }
    (void)ReadFile(h, data, size, &got, NULL);
    CloseHandle(h);
    data[got] = 0;
    p = data;
    while (*p && g_entry_n < VSUB_MAX) {
        char* nl = strchr(p, '\n');
        char* end = nl ? nl : p + strlen(p);
        char* c1; char* c2; char* c3; char* c4;
        uint32_t id = 0, media = 0, ms = 0;
        uint8_t langMask = 0;
        char* t = NULL;
        while (end > p && (end[-1] == '\r' || end[-1] == '\n')) end--;
        if (end > p && *p != '#') {
            c1 = memchr(p, '\t', (size_t)(end - p));
            c2 = c1 ? memchr(c1 + 1, '\t', (size_t)(end - c1 - 1)) : NULL;
            c3 = c2 ? memchr(c2 + 1, '\t', (size_t)(end - c2 - 1)) : NULL;
            if (c1 && c2 && c3 && (langMask = lang_bit(p, (size_t)(c1 - p))) != 0) {
                c4 = memchr(c3 + 1, '\t', (size_t)(end - c3 - 1));
                if (c4 &&
                    parse_u32(c1 + 1, (size_t)(c2 - c1 - 1), &id) &&
                    parse_u32(c2 + 1, (size_t)(c3 - c2 - 1), &media) &&
                    parse_u32(c3 + 1, (size_t)(c4 - c3 - 1), &ms)) t = c4 + 1;
            } else if (c1 && c2 && c3 &&
                parse_u32(p, (size_t)(c1 - p), &id) &&
                parse_u32(c1 + 1, (size_t)(c2 - c1 - 1), &media) &&
                parse_u32(c2 + 1, (size_t)(c3 - c2 - 1), &ms)) {
                langMask = 1;
                t = c3 + 1;
            }
            if (t && id && media && ms >= 200) {
                wchar_t wtext[VSUB_TEXT_MAX];
                int wn = MultiByteToWideChar(CP_UTF8, 0, t, (int)(end - t), wtext, VSUB_TEXT_MAX - 1);
                if (wn > 0) {
                    wtext[wn] = 0;
                    g_entries[g_entry_n].id = id;
                    g_entries[g_entry_n].mediaId = media;
                    g_entries[g_entry_n].displayMs = ms;
                    g_entries[g_entry_n].langMask = langMask;
                    g_entries[g_entry_n].officialIdx = 0;
                    memcpy(g_entries[g_entry_n].text, wtext, (SIZE_T)(wn + 1) * sizeof(wchar_t));
                    g_entry_n++;
                }
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    HeapFree(GetProcessHeap(), 0, data);
}

static int copy_text_column(wchar_t* dst, const char* start, const char* end)
{
    int n;
    if (end <= start) { dst[0] = 0; return 0; }
    n = MultiByteToWideChar(CP_UTF8, 0, start, (int)(end - start), dst, VSUB_TEXT_MAX - 1);
    if (n <= 0) { dst[0] = 0; return 0; }
    dst[n] = 0;
    return n;
}

/* Optional companion table:
 * event_id <TAB> media_id(wem) <TAB> official_ja <TAB> official_en <TAB> official_ko
 * Only runtime rows that have official localized dialogue appear here. */
static void load_official_table(void)
{
    wchar_t path[MAX_PATH];
    HANDLE h;
    DWORD size, got = 0;
    char* data;
    char* p;
    g_official_n = 0;
    dir_file(path, L"subs_official.tsv");
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    size = GetFileSize(h, NULL);
    if (size == INVALID_FILE_SIZE || size == 0 || size > 8u * 1024u * 1024u) { CloseHandle(h); return; }
    data = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)size + 1u);
    if (!data) { CloseHandle(h); return; }
    (void)ReadFile(h, data, size, &got, NULL);
    CloseHandle(h);
    data[got] = 0;
    p = data;
    while (*p && g_official_n < VSUB_MAX) {
        char* nl = strchr(p, '\n');
        char* end = nl ? nl : p + strlen(p);
        char* c1; char* c2; char* c3; char* c4;
        uint32_t id = 0, media = 0;
        while (end > p && (end[-1] == '\r' || end[-1] == '\n')) end--;
        if (end > p && *p != '#') {
            c1 = memchr(p, '\t', (size_t)(end - p));
            c2 = c1 ? memchr(c1 + 1, '\t', (size_t)(end - c1 - 1)) : NULL;
            c3 = c2 ? memchr(c2 + 1, '\t', (size_t)(end - c2 - 1)) : NULL;
            c4 = c3 ? memchr(c3 + 1, '\t', (size_t)(end - c3 - 1)) : NULL;
            if (c1 && c2 && c3 && c4 &&
                parse_u32(p, (size_t)(c1 - p), &id) &&
                parse_u32(c1 + 1, (size_t)(c2 - c1 - 1), &media) && id && media) {
                VsubOfficial* o = &g_official[g_official_n];
                if (copy_text_column(o->ja, c2 + 1, c3) > 0 &&
                    copy_text_column(o->en, c3 + 1, c4) > 0 &&
                    copy_text_column(o->ko, c4 + 1, end) > 0) {
                    o->id = id;
                    o->mediaId = media;
                    g_official_n++;
                }
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    HeapFree(GetProcessHeap(), 0, data);
    {
        int i;
        for (i = 0; i < g_entry_n; i++) {
            int j;
            for (j = 0; j < g_official_n; j++) {
                if (g_entries[i].id == g_official[j].id &&
                    g_entries[i].mediaId == g_official[j].mediaId) {
                    g_entries[i].officialIdx = j + 1;
                    break;
                }
            }
        }
    }
}

static const wchar_t* displayed_text(const VsubEntry* e)
{
    LONG lang = g_display_lang;
    if (lang != 2 && e->officialIdx > 0 && e->officialIdx <= g_official_n) {
        const VsubOfficial* o = &g_official[e->officialIdx - 1];
        if (lang == 1 && o->ja[0]) return o->ja;
        if (lang == 4 && o->en[0]) return o->en;
        if (lang == 8 && o->ko[0]) return o->ko;
    }
    /* Chinese is zh listening text; so is the fallback for rows without an
     * official translation in the selected display language. */
    return e->text;
}

static int event_known(uint32_t id)
{
    int i;
    LONG enabled = g_lang_mask;
    for (i = 0; i < g_entry_n; i++)
        if (g_entries[i].id == id && (g_entries[i].langMask & enabled)) return 1;
    return 0;
}

static VsubEntry* find_entry_media(uint32_t id, uint32_t mediaId)
{
    int i;
    LONG enabled = g_lang_mask;
    for (i = 0; i < g_entry_n; i++)
        if (g_entries[i].id == id && g_entries[i].mediaId == mediaId &&
            (g_entries[i].langMask & enabled)) return &g_entries[i];
    return NULL;
}

/* Only when every row of the event carries identical text can it be shown
 * without knowing which media is playing. */
static VsubEntry* find_fallback(uint32_t id)
{
    VsubEntry* first = NULL;
    int i;
    LONG enabled = g_lang_mask;
    for (i = 0; i < g_entry_n; i++) {
        if (g_entries[i].id != id || !(g_entries[i].langMask & enabled)) continue;
        if (!first) first = &g_entries[i];
        else if (wcscmp(displayed_text(first), displayed_text(&g_entries[i])) != 0) return NULL;
    }
    return first;
}

/* Mounted flight is a direct-voice event: the game plays it audibly, but it
 * never enters Wwise's source-position table (rc94 for its full lifetime).
 * Greeting is deliberately absent here: it does enter the table, just late. */
static int is_mounted_flight_voice(uint32_t id)
{
    static const uint32_t ids[] = {
        361639066u, 3617790447u, 1650646324u, 3086143329u, 3632763838u,
        2964375267u, 1233256088u, 556042149u, 831630034u, 3231611440u,
        2667933051u, 347893526u, 3616405625u, 2671189196u, 4163742151u,
        1787763506u, 1856421624u, 2669380355u, 1865816888u, 3395731841u,
        320380784u
    };
    size_t i;
    for (i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) if (ids[i] == id) return 1;
    return 0;
}

/* mode: 0 = exact media match, 1 = UI-only guess (not used by default),
 * 2 = event has one unique text and GetSourcePlayPosition confirmed it,
 * 3 = known audible exploration one-shot (hub greeting / mounted flight). */
static void publish(const VsubEntry* e, const VsubPending* p, int32_t rc, int mode)
{
    VsubShared* s = g_shared;
    HANDLE h;
    wchar_t path[MAX_PATH];
    char stamp[24];
    char u8[VSUB_TEXT_MAX * 3];
    char line[4096];
    int un = 0, n;
    DWORD wrote = 0;
    DWORD rel = p ? (DWORD)(GetTickCount() - p->startTick) : 0;
    if (!s) return;
    InterlockedIncrement(&s->seq);
    s->version = VSUB_SHARED_VER;
    s->eventId = e->id;
    s->displayMs = e->displayMs;
    wcsncpy(s->text, displayed_text(e), VSUB_TEXT_MAX - 1);
    s->text[VSUB_TEXT_MAX - 1] = 0;
    s->serial = ++g_serial;
    InterlockedIncrement(&s->seq);

    InterlockedIncrement(&g_captures);
    if (mode == 0) InterlockedIncrement(&g_media_captures);
    else InterlockedIncrement(&g_fallback_captures);
    if (p) {
        g_last_playing = p->playingID;
        g_last_rc = rc;
        g_last_count = (long)p->lastCount;
        if (mode == 0 && p->posN > 0) {
            g_last_media = p->pos[0].mediaID;
            g_last_node = p->pos[0].audioNodeID;
        }
    }
    g_last_event = e->id;

    timestamp(stamp, sizeof(stamp));
    un = WideCharToMultiByte(CP_UTF8, 0, displayed_text(e), -1, u8, sizeof(u8), NULL, NULL);
    if (un < 1) { u8[0] = 0; un = 1; }
    n = snprintf(line, sizeof(line),
        "%s\t%s\t%lu\t%lu\t%lu\t%lu\t%lu\t%lu\t%lu\t%ld\t%d\t%s\r\n",
        stamp, mode == 0 ? "MEDIA" : (mode == 2 ? "POSONLY" : (mode == 3 ? "MOUNTED" : "FALLBACK")), (unsigned long)rel,
        (unsigned long)s->serial,
        (unsigned long)(p ? p->playingID : 0), (unsigned long)e->id,
        (unsigned long)e->mediaId,
        (unsigned long)((mode == 0 && p && p->posN > 0) ? p->pos[0].audioNodeID : 0),
        (unsigned long)e->displayMs, (long)rc, p ? p->attempts : 0, u8);
    if (n <= 0) return;
    if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
    dir_file(path, L"vsub_captures.txt");
    h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        (void)WriteFile(h, line, (DWORD)n, &wrote, NULL);
        CloseHandle(h);
    }
}

static void trace_unresolved(const VsubPending* p, const char* reason)
{
    char stamp[24];
    char posbuf[768];
    char hookbuf[96];
    char line[1536];
    size_t used = 0;
    uint32_t i;
    int n;
    int hslot = -1, horig = 0, hhooked = 0;
    int hfound = vsub_hook_lookup(p->playingID, &hslot, &horig, &hhooked);
    timestamp(stamp, sizeof(stamp));
    posbuf[0] = 0;
    for (i = 0; i < p->posN && i < 8; i++) {
        n = snprintf(posbuf + used, sizeof(posbuf) - used, "%s%lu:%lu:%ld:%lu",
            i ? "," : "", (unsigned long)p->pos[i].audioNodeID, (unsigned long)p->pos[i].mediaID,
            (long)p->pos[i].msTime, (unsigned long)p->pos[i].samplePosition);
        if (n <= 0 || (size_t)n >= sizeof(posbuf) - used) break;
        used += (size_t)n;
    }
    _snprintf(hookbuf, sizeof(hookbuf), "%d:%d:%d:%d", hfound, hslot, horig, hhooked);
    hookbuf[sizeof(hookbuf) - 1] = 0;
    n = snprintf(line, sizeof(line), "%s\t%s\t%lu\t%lu\t%lu\t%ld\t%lu\t%d\t%s\talt=%ld:%ld:%ld:%ld:%lu\thook=%s\tsb=%ld:%.3f:%d\r\n",
        stamp, reason, (unsigned long)(DWORD)(GetTickCount() - p->startTick),
        (unsigned long)p->playingID, (unsigned long)p->eventId,
        (long)p->lastRc, (unsigned long)p->lastCount, p->attempts, posbuf,
        (long)p->altRc, (long)p->altMs, (long)p->altRcFalse,
        (long)p->posRcFalse, (unsigned long)p->posCntFalse, hookbuf,
        (long)p->sbRc, (double)p->sbBuffered, p->sbBuffering ? 1 : 0);
    if (n <= 0) return;
    if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
    append_line(L"vsub_trace.txt", line);
}

/* Returns 1 when the pending record is finished (published or given up).
 * Only Wwise-confirmed playing media may be published. Many game systems post
 * voice events that never start an audible source (rc 94, no position data).
 * Guessing a line for those produces subtitles while nobody is speaking. */
static int try_resolve(VsubPending* p, int final)
{
    uint32_t i;
    int anyNonzero = 0;
    int mismatch = 0;
    if (g_get_positions && p->attempts < VSUB_POS_MAX_ATTEMPTS) {
        AkSourcePosition pos[VSUB_MAX_POS];
        uint32_t cnt = VSUB_MAX_POS;
        int32_t rc;
        ZeroMemory(pos, sizeof(pos));
        rc = g_get_positions(p->playingID, pos, &cnt, true);
        p->attempts++;
        if (p->attempts == 1 || p->attempts == 8 || p->attempts == 39 || p->attempts == 80 ||
            p->attempts == 150 || p->attempts == 280 || p->attempts == 450 ||
            p->attempts == 600 || p->attempts == 740) {
            char why[24];
            snprintf(why, sizeof(why), "attempt%d", p->attempts);
            dump_engine(why, p->playingID, p->eventId);
        }
        p->lastRc = rc;
        if (rc == 1) {
            if (cnt > VSUB_MAX_POS) cnt = VSUB_MAX_POS;
            p->lastCount = cnt;
            if ((long)cnt > (long)g_best_count) g_best_count = (long)cnt;
            p->posN = cnt > 8 ? 8 : cnt;
            for (i = 0; i < p->posN; i++) p->pos[i] = pos[i];
        }
    } else if (!g_get_positions) {
        p->lastRc = -1;
    }

    /* Some voices report rc=94 from GetSourcePlayPositions even though the
     * source is live. Keep independent evidence from the simpler position
     * query, and also try the positions query without the numerical flag. */
    if (g_get_position) {
        int32_t ms = -1;
        p->altRc = g_get_position(p->playingID, &ms, true);
        p->altMs = ms;
        ms = -1;
        p->altRcFalse = g_get_position(p->playingID, &ms, false);
        if (p->altRc != 1 && p->altRcFalse == 1) {
            p->altRc = p->altRcFalse;
            p->altMs = ms;
        }
    } else {
        p->altRc = -1;
    }
    if (g_get_buffering) {
        float buffered = -1.0f;
        bool isBuffering = false;
        p->sbRc = g_get_buffering(p->playingID, &buffered, &isBuffering);
        p->sbBuffered = buffered;
        p->sbBuffering = isBuffering;
    } else {
        p->sbRc = -1;
    }
    if (g_get_positions && p->lastRc != 1) {
        AkSourcePosition pos2[VSUB_MAX_POS];
        uint32_t cnt2 = VSUB_MAX_POS;
        ZeroMemory(pos2, sizeof(pos2));
        p->posRcFalse = g_get_positions(p->playingID, pos2, &cnt2, false);
        if (p->posRcFalse == 1) {
            if (cnt2 > VSUB_MAX_POS) cnt2 = VSUB_MAX_POS;
            p->posCntFalse = cnt2;
            if (cnt2 > 0) {
                p->lastRc = p->posRcFalse;
                p->lastCount = cnt2;
                p->posN = cnt2 > 8 ? 8 : cnt2;
                for (i = 0; i < p->posN; i++) p->pos[i] = pos2[i];
                p->posUsedFalse = 1;
            }
        }
    }

    if (p->lastRc == 1 && p->posN > 0) {
        for (i = 0; i < p->posN; i++) {
            VsubEntry* e;
            if (p->pos[i].mediaID) anyNonzero = 1;
            if (!p->pos[i].mediaID) continue;
            e = find_entry_media(p->eventId, p->pos[i].mediaID);
            if (e) {
                publish(e, p, p->lastRc, 0);
                return 1;
            }
        }
        if (anyNonzero) { mismatch = 1; p->mismatch = 1; }
    }

    if (!final && !mismatch) return 0;

    /* If exact media identification failed, a live source position from the
     * independent SoundEngine query is still proof the voice is playing.
     * Only show this when every row of the event has the same text. */
    if (!mismatch && p->altRc == 1 && p->altMs >= 0) {
        VsubEntry* fb = find_fallback(p->eventId);
        if (fb) {
            publish(fb, p, 1, 2);
            return 1;
        }
    }
    InterlockedIncrement(&g_unresolved);
    if (mismatch) InterlockedIncrement(&g_mismatches);
    trace_unresolved(p, mismatch ? "MISMATCH" : (!g_get_positions ? "NOAPI" : "TIMEOUT"));
    return 1;
}

static void on_event(uint32_t ev, uint32_t v)
{
    VsubPending* slot = NULL;
    int i;
    if (!ev || ev == 0xFFFFFFFFu) return;
    if (!event_known(ev)) return;
    InterlockedIncrement(&g_candidates);
    for (i = 0; i < VSUB_PENDING; i++) {
        if (!g_pending[i].active) { slot = &g_pending[i]; break; }
    }
    if (!slot) return;
    ZeroMemory(slot, sizeof(*slot));
    slot->active = 1;
    slot->playingID = v;
    slot->eventId = ev;
    slot->startTick = GetTickCount();
    InterlockedIncrement(&g_pending_count);
    dump_engine("on_event", slot->playingID, slot->eventId);
    if (try_resolve(slot, 0)) {
        slot->active = 0;
        InterlockedDecrement(&g_pending_count);
    }
}

static void process_pending(DWORD now)
{
    int i;
    for (i = 0; i < VSUB_PENDING; i++) {
        VsubPending* p = &g_pending[i];
        int final;
        if (!p->active) continue;
        final = (now - p->startTick >= VSUB_POS_RETRY_MS);
        /* Poll densely for the first second, then 20 times a second until the
         * delayed Wwise action actually starts its source (or we give up). */
        if (!final && now - p->startTick >= 1000u && now - p->lastPollTick < 50u) continue;
        p->lastPollTick = now;
        if (try_resolve(p, final)) {
            p->active = 0;
            InterlockedDecrement(&g_pending_count);
        }
    }
}

static DWORD WINAPI poll_thread(LPVOID arg)
{
    uint32_t last;
    DWORD lastStatus;
    DWORD lastSettings;
    (void)arg;
    if (!g_counter) return 0;
    last = *g_counter;
    lastStatus = GetTickCount();
    lastSettings = lastStatus;
    while (!g_stop) {
        uint32_t c, v, steps = 0;
        DWORD now;
        Sleep(8);
        InterlockedIncrement(&g_poll_ticks);
        c = *g_counter;
        if (c != last) {
            if (c < last) {
                last = c;
            } else {
                if (c - last > 4096u) v = c - 1u; else v = last;
                while (v != c && steps++ < 512u) {
                    uint32_t ev;
                    v++;
                    if (!g_event_from_playing) break;
                    ev = g_event_from_playing(v);
                    on_event(ev, v);
                }
                last = c;
            }
        }
        now = GetTickCount();
        if (now - lastSettings >= 500u) {
            load_lang_settings();
            lastSettings = now;
        }
        process_pending(now);
        if (now - lastStatus >= 2000) {
            write_status("running");
            lastStatus = now;
        }
    }
    return 0;
}

static void start_overlay(void)
{
    wchar_t exe[MAX_PATH];
    wchar_t cmd[MAX_PATH * 2];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD pid = GetCurrentProcessId();
    lstrcpynW(exe, g_dir, MAX_PATH - 32);
    lstrcatW(exe, L"overlay.exe");
    _snwprintf(cmd, MAX_PATH * 2 - 1, L"\"%ls\" --pid %lu", exe, (unsigned long)pid);
    cmd[MAX_PATH * 2 - 1] = 0;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);
    if (CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, g_dir, &si, &pi)) {
        g_overlay_pid = pi.dwProcessId;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        g_overlay_err = GetLastError();
    }
}

__declspec(dllexport) int vsub_start(void)
{
    HANDLE t;
    HMODULE exe;
    DWORD pid;
    if (InterlockedCompareExchange(&g_started, 1, 0) != 0) return 0;
    dir_from_module();
    load_table();
    load_official_table();
    load_lang_settings();
    reset_log(L"vsub_captures.txt",
        "time\tkind\trel_ms\tserial\tplaying_id\tevent_id\tmedia_id\taudio_node_id\tdisplay_ms\trc\tattempts\ttext\r\n");
    reset_log(L"vsub_trace.txt",
        "time\tresult\trel_ms\tplaying_id\tevent_id\trc\tcount\tattempts\tpositions(node:media:ms:sample)\r\n");
    reset_log(L"vsub_engine.txt", "");
    exe = GetModuleHandleW(NULL);
    g_engine_addr = (void*)((uintptr_t)exe + 0xc9a72b0u);
    g_engine_ok = g_engine_addr != NULL;
    dump_engine("start", 0, 0);
    g_event_from_playing = (FnEventFromPlaying)(void*)GetProcAddress(exe,
        "?GetEventIDFromPlayingID@Query@SoundEngine@AK@@YAII@Z");
    g_get_positions = (FnGetSourcePlayPositions)(void*)GetProcAddress(exe,
        "?GetSourcePlayPositions@SoundEngine@AK@@YA?AW4AKRESULT@@IPEAUAkSourcePosition@@PEAI_N@Z");
    g_get_position = (FnGetSourcePlayPosition)(void*)GetProcAddress(exe,
        "?GetSourcePlayPosition@SoundEngine@AK@@YA?AW4AKRESULT@@IPEAH_N@Z");
    g_get_buffering = (FnGetSourceStreamBuffering)(void*)GetProcAddress(exe,
        "?GetSourceStreamBuffering@SoundEngine@AK@@YA?AW4AKRESULT@@IAEAHAEA_N@Z");
    g_go_from_playing = (FnGameObjectFromPlaying)(void*)GetProcAddress(exe,
        "?GetGameObjectFromPlayingID@Query@SoundEngine@AK@@YA_KI@Z");
    g_ids_from_go = (FnPlayingIDsFromGameObject)(void*)GetProcAddress(exe,
        "?GetPlayingIDsFromGameObject@Query@SoundEngine@AK@@YA?AW4AKRESULT@@_KAEAIPEAI@Z");
    g_counter = (const volatile uint32_t*)(void*)GetProcAddress(exe,
        "?g_PlayingID@SoundEngine@AK@@3HC");
    g_counter_ok = g_counter ? 1 : 0;
    g_query_ok = g_event_from_playing ? 1 : 0;
    g_pos_ok = g_get_positions ? 1 : 0;
    vsub_hooks_install();
    pid = GetCurrentProcessId();
    if (g_counter && g_event_from_playing) {
        _snwprintf(g_shared_name, 127, L"Local\\SilverVoiceSubtitle_%lu", (unsigned long)pid);
        g_shared_name[127] = 0;
        g_mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                                       (DWORD)sizeof(VsubShared), g_shared_name);
        if (g_mapping) {
            g_shared = (VsubShared*)MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(VsubShared));
            if (g_shared) {
                ZeroMemory(g_shared, sizeof(VsubShared));
                g_shared->version = VSUB_SHARED_VER;
                start_overlay();
                t = CreateThread(NULL, 0, poll_thread, NULL, 0, NULL);
                if (t) CloseHandle(t);
            }
        }
    }
    write_status("started");
    return 0;
}

__declspec(dllexport) int vsub_stop(void)
{
    g_stop = 1;
    return 0;
}

__declspec(dllexport) int vsub_status(void)
{
    write_status("queried");
    return g_entry_n;
}
