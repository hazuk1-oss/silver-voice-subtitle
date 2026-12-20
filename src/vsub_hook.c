/* vsub_hook.c - 让 Wwise 保留播放位置查询标志，从而拿到真正发声的 mediaID。
 * 仅在进程内对 4 个导出的 AK::SoundEngine::PostEvent 重载加轻量跳板。
 * 任何一步失败都只记录状态，绝不改动原函数的返回或参数语义。 */
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>
#include "MinHook.h"
#include "hde64.h"

#define VSUB_AK_ENABLE_POS 0x100000u

typedef unsigned int (__cdecl *PostEventAny)(uintptr_t, uintptr_t, uint32_t,
    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

static PostEventAny g_orig[4];
typedef struct {
    volatile uint32_t playingID;
    volatile LONG slot;
    volatile LONG origFlags;
    volatile LONG hookedFlags;
} VsubHookRec;
#define VSUB_HOOK_RING 512
static VsubHookRec g_hook_ring[VSUB_HOOK_RING];
static volatile LONG g_hook_ring_pos = 0;
volatile LONG g_hook_calls = 0;
volatile LONG g_hook_fail_calls = 0;
volatile LONG g_hook_last_orig_flags = 0;
volatile LONG g_hook_last_flags = 0;
int g_hook_init_rc = -1;
int g_hook_install_rc = -1;
int g_hook_create[4] = {-1, -1, -1, -1};
int g_hook_enabled[4] = {-1, -1, -1, -1};

static int g_install_attempted = 0;
static int g_attempts = 0;
static int g_created[4] = {0, 0, 0, 0};
static LPVOID g_target[4] = {NULL, NULL, NULL, NULL};
static volatile LONG g_retry_started = 0;
static int g_mh_tried = 0;
static int g_mh_ready = 0;
static DWORD WINAPI hook_retry_thread(LPVOID arg);
__declspec(dllexport) int vsub_hooks_ok(void);

static void diag_line(const char* fmt, ...)
{
    wchar_t path[MAX_PATH];
    HMODULE self = NULL;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(LPVOID)&diag_line, &self))
        return;
    DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return;
    wcscpy(slash + 1, L"vsub_hookdiag.txt");
    FILE* f = _wfopen(path, L"a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fclose(f);
}

/* Some exports are import-style thunks. Follow direct jumps to the real body
 * before installing an inline hook. */
static LPVOID resolve_thunk(LPVOID p)
{
    for (int depth = 0; depth < 6 && p; depth++) {
        BYTE* b = (BYTE*)p;
        if (b[0] == 0xE9) {
            int32_t rel;
            memcpy(&rel, b + 1, 4);
            p = (LPVOID)(b + 5 + rel);
            continue;
        }
        if (b[0] == 0xFF && b[1] == 0x25) {
            int32_t disp;
            memcpy(&disp, b + 2, 4);
            LPVOID dest = NULL;
            memcpy(&dest, b + 6 + disp, sizeof(dest));
            if (!dest) break;
            p = dest;
            continue;
        }
        break;
    }
    return p;
}

/* Independent fallback hook. MinHook occasionally fails to place its
 * trampoline near the game executable. This copy-and-patch hook finds a
 * trampoline page anywhere in the rel32 range and uses an absolute indirect
 * jump that clobbers no registers. */
typedef struct {
    BYTE* target;
    BYTE* tramp;
    int copyLen;
    int active;
} RawHook;
static RawHook g_raw[4];
static int g_manual[4] = {0, 0, 0, 0};

static BYTE* alloc_tramp_near(LPVOID target)
{
    SYSTEM_INFO si;
    ULONG_PTR gran;
    ULONG_PTR t = (ULONG_PTR)target;
    const ULONG_PTR RANGE = 0x70000000ULL;
    ULONG_PTR lo, hi, a;
    GetSystemInfo(&si);
    gran = si.dwAllocationGranularity;
    lo = (t > RANGE) ? (t - RANGE) : gran;
    hi = t + RANGE;
    if (hi < t) hi = (ULONG_PTR)-1;
    a = lo & ~(gran - 1);
    while (a < hi) {
        MEMORY_BASIC_INFORMATION mbi;
        ULONG_PTR base, end, cand;
        int tries = 0;
        if (!VirtualQuery((LPVOID)a, &mbi, sizeof(mbi))) break;
        base = (ULONG_PTR)mbi.BaseAddress;
        end = base + mbi.RegionSize;
        if (mbi.State == MEM_FREE) {
            cand = (base + gran - 1) & ~(gran - 1);
            while (cand + 0x1000 <= end && cand < hi && tries < 8) {
                void* p = VirtualAlloc((LPVOID)cand, 0x1000,
                    MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                if (p) return (BYTE*)p;
                cand += gran;
                tries++;
            }
        }
        if (end <= a) break;
        a = end;
    }
    return NULL;
}

static int raw_hook_create(int idx, LPVOID target, LPVOID detour)
{
    static const int need = 14;
    BYTE* src = (BYTE*)target;
    BYTE* tr;
    BYTE patch[32];
    hde64s hs;
    int copied = 0, pos = 0;
    DWORD oldProt = 0;
    while (copied < need) {
        unsigned int len = hde64_disasm(src + copied, &hs);
        if (!len || (hs.flags & F_ERROR) || copied + (int)len > 32)
            return -1;
        copied += (int)len;
    }
    tr = alloc_tramp_near(target);
    if (!tr) return -2;
    while (pos < copied) {
        unsigned int len = hde64_disasm(src + pos, &hs);
        if (hs.flags & F_RELATIVE) return -3;
        memcpy(tr + pos, src + pos, len);
        if ((hs.modrm & 0xC7) == 0x05) {
            uint32_t* rel = (uint32_t*)(tr + pos + len - ((hs.flags & 0x3C) >> 2) - 4);
            ULONG_PTR dest = (ULONG_PTR)(src + pos) + len + (int32_t)hs.disp.disp32;
            *rel = (uint32_t)(dest - ((ULONG_PTR)(tr + pos) + len));
        }
        pos += (int)len;
    }
    tr[copied] = 0xFF;
    tr[copied + 1] = 0x25;
    *(uint32_t*)(tr + copied + 2) = 0;
    *(uint64_t*)(tr + copied + 6) = (uint64_t)(ULONG_PTR)(src + copied);

    memset(patch, 0x90, sizeof(patch));
    patch[0] = 0xFF;
    patch[1] = 0x25;
    *(uint32_t*)(patch + 2) = 0;
    *(uint64_t*)(patch + 6) = (uint64_t)(ULONG_PTR)detour;
    if (!VirtualProtect(target, copied, PAGE_EXECUTE_READWRITE, &oldProt)) return -4;
    memcpy(target, patch, copied);
    FlushInstructionCache(GetCurrentProcess(), target, copied);
    VirtualProtect(target, copied, oldProt, &oldProt);
    g_raw[idx].target = src;
    g_raw[idx].tramp = tr;
    g_raw[idx].copyLen = copied;
    g_raw[idx].active = 1;
    diag_line("raw_hook slot=%d target=%p tramp=%p copied=%d first=%02X%02X\n",
        idx, target, tr, copied, src[0], src[1]);
    return 0;
}

static unsigned int __cdecl call_orig(int idx, uintptr_t a, uintptr_t b, uint32_t flags,
    uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f, uintptr_t g)
{
    uint32_t hooked;
    unsigned int ret;
    LONG n;
    VsubHookRec* rec;
    PostEventAny orig = g_orig[idx];
    if (!orig) {
        InterlockedIncrement(&g_hook_fail_calls);
        return 0;
    }
    g_hook_last_orig_flags = (LONG)flags;
    hooked = flags | VSUB_AK_ENABLE_POS;
    g_hook_last_flags = (LONG)hooked;
    InterlockedIncrement(&g_hook_calls);
    ret = orig(a, b, hooked, c, d, e, f, g);
    n = InterlockedIncrement(&g_hook_ring_pos) - 1;
    rec = &g_hook_ring[(ULONG)n % VSUB_HOOK_RING];
    rec->slot = idx;
    rec->origFlags = (LONG)flags;
    rec->hookedFlags = (LONG)hooked;
    rec->playingID = ret;
    return ret;
}

__declspec(dllexport) int vsub_hook_lookup(uint32_t playingID, int* slot, int* origFlags, int* hookedFlags)
{
    LONG end = g_hook_ring_pos;
    LONG n = end > VSUB_HOOK_RING ? end - VSUB_HOOK_RING : 0;
    for (; n < end; n++) {
        VsubHookRec* rec = &g_hook_ring[(ULONG)n % VSUB_HOOK_RING];
        if (rec->playingID == playingID && rec->playingID != 0) {
            *slot = (int)rec->slot;
            *origFlags = (int)rec->origFlags;
            *hookedFlags = (int)rec->hookedFlags;
            return 1;
        }
    }
    return 0;
}

static unsigned int __cdecl detour0(uintptr_t a, uintptr_t b, uint32_t flags,
    uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f, uintptr_t g)
{ return call_orig(0, a, b, flags, c, d, e, f, g); }
static unsigned int __cdecl detour1(uintptr_t a, uintptr_t b, uint32_t flags,
    uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f, uintptr_t g)
{ return call_orig(1, a, b, flags, c, d, e, f, g); }
static unsigned int __cdecl detour2(uintptr_t a, uintptr_t b, uint32_t flags,
    uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f, uintptr_t g)
{ return call_orig(2, a, b, flags, c, d, e, f, g); }
static unsigned int __cdecl detour3(uintptr_t a, uintptr_t b, uint32_t flags,
    uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f, uintptr_t g)
{ return call_orig(3, a, b, flags, c, d, e, f, g); }

__declspec(dllexport) int vsub_hooks_install(void)
{
    static const char* names[4] = {
        "?PostEvent@SoundEngine@AK@@YAII_KIP6AXW4AkCallbackType@@PEAUAkCallbackInfo@@@ZPEAXIPEAUAkExternalSourceInfo@@I@Z",
        "?PostEvent@SoundEngine@AK@@YAII_KIP6AXW4AkCallbackType@@PEAUAkCallbackInfo@@@ZPEAXPEAUAkCustomParamType@@I@Z",
        "?PostEvent@SoundEngine@AK@@YAIPEBD_KIP6AXW4AkCallbackType@@PEAUAkCallbackInfo@@@ZPEAXIPEAUAkExternalSourceInfo@@I@Z",
        "?PostEvent@SoundEngine@AK@@YAIPEB_W_KIP6AXW4AkCallbackType@@PEAUAkCallbackInfo@@@ZPEAXIPEAUAkExternalSourceInfo@@I@Z"
    };
    static LPVOID detours[4] = {(LPVOID)detour0, (LPVOID)detour1, (LPVOID)detour2, (LPVOID)detour3};
    HMODULE exe;
    MH_STATUS st;
    int i;
    if (g_install_attempted) return g_hook_install_rc;
    g_install_attempted = 1;
    exe = GetModuleHandleW(NULL);
    if (!g_mh_tried) {
        g_mh_tried = 1;
        st = MH_Initialize();
        g_hook_init_rc = (int)st;
        g_mh_ready = (st == MH_OK);
        g_hook_install_rc = (int)st;
    }

    g_attempts++;
    for (i = 0; i < 4; i++) {
        if (g_created[i] && g_orig[i] &&
            (g_manual[i] || g_hook_enabled[i] == MH_OK)) continue;
        LPVOID raw = (LPVOID)GetProcAddress(exe, names[i]);
        LPVOID target = resolve_thunk(raw);
        LPVOID orig = NULL;
        if (g_attempts <= 12) {
            diag_line("attempt=%d slot=%d raw=%p body=%p rawbytes=", g_attempts, i, raw, target);
            if (raw) {
                const unsigned char* rb = (const unsigned char*)raw;
                for (int k = 0; k < 16; k++) diag_line("%02X", rb[k]);
            }
            diag_line(" bodybytes=");
            if (target) {
                const unsigned char* bb = (const unsigned char*)target;
                for (int k = 0; k < 32; k++) diag_line("%02X", bb[k]);
            }
            diag_line("\n");
        }
        if (!raw || !target) { g_hook_create[i] = -2; continue; }
        if (g_created[i]) {
            if (!g_manual[i]) {
                st = MH_EnableHook(g_target[i]);
                g_hook_enabled[i] = (int)st;
            }
            continue;
        }
        st = g_mh_ready ? MH_CreateHook(target, detours[i], &orig) : MH_ERROR_NOT_INITIALIZED;
        if (st != MH_OK && target != raw) {
            LPVOID orig2 = NULL;
            MH_STATUS st2 = MH_CreateHook(raw, detours[i], &orig2);
            diag_line("fallback raw slot=%d st=%d\n", i, (int)st2);
            if (st2 == MH_OK) { st = st2; orig = orig2; target = raw; }
        }
        g_hook_create[i] = (int)st;
        diag_line("slot=%d mh_create=%d orig=%p\n", i, (int)st, orig);
        if (st == MH_OK && orig) {
            g_created[i] = 1;
            g_target[i] = target;
            g_orig[i] = (PostEventAny)orig;
            st = MH_EnableHook(g_target[i]);
            g_hook_enabled[i] = (int)st;
            if (st == MH_OK) continue;
            g_orig[i] = NULL;
        }
        /* MinHook failed (typically status 9). Install our own trampoline. */
        orig = NULL;
        {
            int rr = raw_hook_create(i, target, detours[i]);
            diag_line("slot=%d manual_rc=%d target=%p detour=%p\n", i, rr, target, detours[i]);
            if (rr == 0 && g_raw[i].tramp) orig = (LPVOID)g_raw[i].tramp;
        }
        if (orig) {
            g_manual[i] = 1;
            g_created[i] = 1;
            g_target[i] = target;
            g_orig[i] = (PostEventAny)orig;
            g_hook_enabled[i] = MH_OK;
        }
    }
    {
        int ok = 0;
        for (i = 0; i < 4; i++) if (g_orig[i] && (g_manual[i] || g_hook_enabled[i] == MH_OK)) ok++;
        if (ok < 4 && InterlockedCompareExchange(&g_retry_started, 1, 0) == 0)
            CreateThread(NULL, 0, hook_retry_thread, NULL, 0, NULL);
    }
    return g_hook_install_rc;
}

static DWORD WINAPI hook_retry_thread(LPVOID arg)
{
    int i;
    (void)arg;
    for (i = 0; i < 480; i++) {
        if (vsub_hooks_ok() >= 4) break;
        Sleep(250);
        /* g_install_attempted blocks the public entry; re-arm it for a retry. */
        g_install_attempted = 0;
        vsub_hooks_install();
    }
    diag_line("retry_thread end hooks=%d\n", vsub_hooks_ok());
    return 0;
}

__declspec(dllexport) int vsub_hooks_ok(void)
{
    int i, n = 0;
    for (i = 0; i < 4; i++) if (g_hook_enabled[i] == MH_OK && g_orig[i]) n++;
    return n;
}

/* Small self-test surface for the independent hook (not called by the mod). */
__declspec(dllexport) int vsub_test_rawhook(int idx, void* target, void* detour)
{
    return raw_hook_create(idx, target, detour);
}
__declspec(dllexport) void* vsub_test_rawhook_tramp(int idx)
{
    return g_raw[idx].tramp;
}
