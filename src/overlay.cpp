// overlay.cpp - SilverVoice external subtitle overlay and settings panel
// A click-through, topmost, per-pixel-alpha layered window rendered with GDI+.
// Reads cues from the shared-memory block written by vsub.dll.
// The same executable also provides a standalone settings editor (--settings,
// or when launched as settings.exe). Both modes read the same settings.ini.
#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <string>
#include <algorithm>
#include <unordered_map>
#include <vector>
#include <cmath>

using namespace Gdiplus;

#pragma pack(push, 1)
typedef struct {
    volatile LONG seq;
    uint32_t serial;
    uint32_t version;
    uint32_t eventId;
    uint32_t displayMs;
    wchar_t  text[512];
} VsubShared;
#pragma pack(pop)

static const wchar_t* kWndClass = L"SilverVoiceSubtitleOverlay";
static const wchar_t* kSettingsClass = L"SilverVoiceSubtitleSettings";
static DWORD g_pid = 0;
static bool g_dumpMode = false;
static bool g_force = false;
static std::wstring g_configFile;

// ---------------------------------------------------------------------------
// Settings shared by the overlay and the settings window.
// ---------------------------------------------------------------------------

struct SubtitleSettings {
    int fontScale = 100;       // percent, 70..200
    int outline = 1;           // 0 none, 1 native-like, 2 bold
    int backing = 0;           // percent of dark plate opacity, 0..100
    int posX = 50;             // horizontal anchor in percent, 0 left .. 100 right
    int bottomTenths = 125;    // distance of the subtitle box bottom from screen bottom, in 0.1%
    bool langJa = true;        // voice-language subtitle switches
    bool langZh = true;
    bool langEn = true;
    bool langKo = true;
    std::string displayLang = "zh";  // subtitle text language, independent of the voice
};

static const char* const kDisplayCodes[4] = { "zh", "ja", "en", "ko" };

static bool validDisplayLang(const std::string& v)
{
    return v == "zh" || v == "ja" || v == "en" || v == "ko";
}

static int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static SubtitleSettings normalized(SubtitleSettings s)
{
    s.fontScale = clampInt(s.fontScale, 70, 200);
    s.outline = clampInt(s.outline, 0, 2);
    s.backing = clampInt(s.backing, 0, 100);
    s.posX = clampInt(s.posX, 0, 100);
    s.bottomTenths = clampInt(s.bottomTenths, 0, 900);
    if (!validDisplayLang(s.displayLang)) s.displayLang = "zh";
    return s;
}

static bool sameSettings(const SubtitleSettings& a, const SubtitleSettings& b)
{
    return a.fontScale == b.fontScale && a.outline == b.outline &&
           a.backing == b.backing && a.posX == b.posX &&
           a.bottomTenths == b.bottomTenths && a.langJa == b.langJa &&
           a.langZh == b.langZh && a.langEn == b.langEn && a.langKo == b.langKo &&
           a.displayLang == b.displayLang;
}

static std::wstring module_dir()
{
    wchar_t exe[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(NULL, exe, (DWORD)(sizeof(exe) / sizeof(exe[0])));
    std::wstring p(exe, n);
    size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}

static std::wstring config_path()
{
    if (!g_configFile.empty()) return g_configFile;
    return module_dir() + L"\\settings.ini";
}

static SubtitleSettings loadSettings(const std::wstring& path)
{
    SubtitleSettings s;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return s;
    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    char* save = NULL;
    for (char* line = strtok_s(buf, "\r\n", &save); line; line = strtok_s(NULL, "\r\n", &save)) {
        char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == ';') continue;
        char* eq = strchr(p, '=');
        if (!eq) continue;
        *eq = 0;
        char* key = p;
        char* val = eq + 1;
        size_t kl = strlen(key);
        while (kl > 0 && (key[kl - 1] == ' ' || key[kl - 1] == '\t')) key[--kl] = 0;
        while (*val == ' ' || *val == '\t') val++;
        if      (strcmp(key, "font_size") == 0)          s.fontScale = atoi(val);
        else if (strcmp(key, "outline") == 0)            s.outline = atoi(val);
        else if (strcmp(key, "backing") == 0)            s.backing = atoi(val);
        else if (strcmp(key, "position_x") == 0)         s.posX = atoi(val);
        else if (strcmp(key, "bottom_pct") == 0)         s.bottomTenths = (int)llround(atof(val) * 10.0);
        else if (strcmp(key, "lang_ja") == 0)            s.langJa = atoi(val) != 0;
        else if (strcmp(key, "lang_zh") == 0)            s.langZh = atoi(val) != 0;
        else if (strcmp(key, "lang_en") == 0)            s.langEn = atoi(val) != 0;
        else if (strcmp(key, "lang_ko") == 0)            s.langKo = atoi(val) != 0;
        else if (strcmp(key, "display_lang") == 0)       s.displayLang = val;
    }
    return normalized(s);
}

static bool saveSettings(const std::wstring& path, const SubtitleSettings& in)
{
    SubtitleSettings s = normalized(in);
    std::wstring tmp = path + L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) return false;
    fprintf(f, "# SilverVoice subtitle settings\r\n");
    fprintf(f, "# font_size: 70-200 percent\r\n");
    fprintf(f, "# outline: 0 (off), 1 (native-like), 2 (bold)\r\n");
    fprintf(f, "# backing: 0-100 percent darkening behind the text\r\n");
    fprintf(f, "# position_x: 0 (left) - 50 (center) - 100 (right)\r\n");
    fprintf(f, "# bottom_pct: distance of subtitle bottom from screen bottom, percent of screen height\r\n");
    fprintf(f, "# voice-language subtitle switches: 1 on, 0 off\r\n");
    fprintf(f, "# display_lang: zh (reviewed listening text), ja / en / ko (official game text)\r\n");
    fprintf(f, "font_size=%d\r\n", s.fontScale);
    fprintf(f, "outline=%d\r\n", s.outline);
    fprintf(f, "backing=%d\r\n", s.backing);
    fprintf(f, "position_x=%d\r\n", s.posX);
    fprintf(f, "bottom_pct=%.1f\r\n", s.bottomTenths / 10.0);
    fprintf(f, "lang_ja=%d\r\n", s.langJa ? 1 : 0);
    fprintf(f, "lang_zh=%d\r\n", s.langZh ? 1 : 0);
    fprintf(f, "lang_en=%d\r\n", s.langEn ? 1 : 0);
    fprintf(f, "lang_ko=%d\r\n", s.langKo ? 1 : 0);
    fprintf(f, "display_lang=%s\r\n", s.displayLang.c_str());
    bool ok = fflush(f) == 0;
    ok = (fclose(f) == 0) && ok;
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Subtitle renderer
// ---------------------------------------------------------------------------

struct Box {
    Bitmap* bmp = nullptr;
    int w = 0, h = 0;
    ~Box() { delete bmp; }
};

static FontFamily* subtitle_family()
{
    // Kept for process lifetime: GDI+ font objects may reference the family
    // while Graphics unwinds, and cues/preview repaints are very frequent.
    static FontFamily* fam = nullptr;
    if (!fam) {
        static const wchar_t* families[] = { L"Noto Sans SC", L"Microsoft YaHei UI", L"Microsoft YaHei", L"SimHei" };
        for (int i = 0; i < 4; i++) {
            FontFamily* f = new FontFamily(families[i]);
            if (f->IsAvailable()) { fam = f; break; }
            delete f;
        }
        if (!fam) fam = new FontFamily(L"Arial");
    }
    return fam;
}

static void addRoundRect(GraphicsPath& p, RectF r, REAL rad)
{
    REAL maxRad = std::min(r.Width, r.Height) * 0.5f;
    if (rad > maxRad) rad = maxRad;
    if (rad < 0) rad = 0;
    REAL d = rad * 2.0f;
    p.Reset();
    if (d <= 0.01f) { p.AddRectangle(r); return; }
    p.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

static void buildTextPath(GraphicsPath& path, const std::wstring& text, FontFamily* fam, int fontPx, REAL y)
{
    path.Reset();
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentNear);
    fmt.SetLineAlignment(StringAlignmentNear);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
    fmt.SetHotkeyPrefix(HotkeyPrefixNone);
    path.AddString(text.c_str(), (INT)text.size(), fam, FontStyleRegular, (REAL)fontPx, PointF(0.0f, y), &fmt);
}

// Native-style text: warm-white fill with a thin dark outline and soft shadow.
// outline: 0 none, 1 native-like, 2 bolder. backing > 0 adds a translucent
// dark rounded plate behind the text. maxTextW bounds glyph width and forces
// wrapping; all lines share one centred axis.
static Box* renderBox(const std::wstring& text, int fontPx, int maxTextW, int outline, int backing)
{
    Box* box = new Box();
    FontFamily* fam = subtitle_family();
    outline = clampInt(outline, 0, 2);
    backing = clampInt(backing, 0, 100);

    // Greedy wrap by real glyph-outline width.
    std::vector<std::wstring> lines;
    size_t pos = 0;
    while (pos < text.size()) {
        while (pos < text.size() && text[pos] == L'\n') pos++;
        if (pos >= text.size()) break;
        size_t lineEnd = text.find(L'\n', pos);
        if (lineEnd == std::wstring::npos) lineEnd = text.size();
        size_t end = lineEnd;
        {
            GraphicsPath probe;
            RectF pb;
            buildTextPath(probe, text.substr(pos, end - pos), fam, fontPx, 0.0f);
            probe.GetBounds(&pb);
            if (pb.Width > (REAL)maxTextW && end > pos + 1) {
                size_t lo = pos + 1, hi = end;
                while (lo < hi) {
                    size_t mid = lo + (hi - lo + 1) / 2;
                    GraphicsPath p;
                    RectF b;
                    buildTextPath(p, text.substr(pos, mid - pos), fam, fontPx, 0.0f);
                    p.GetBounds(&b);
                    if (b.Width <= (REAL)maxTextW) lo = mid; else hi = mid - 1;
                }
                end = lo;
            }
        }
        lines.push_back(text.substr(pos, end - pos));
        pos = end;
        if (pos < lineEnd) {
            // Prefer not to strand closing punctuation at the start of a line.
            static const wchar_t* noLead = L"，。！？、；：…）】》”’.,!?;:)";
            if (wcschr(noLead, text[pos]) && end - pos > 2) {
                lines.back().pop_back();
                pos--;
            }
        }
    }
    if (lines.empty()) lines.push_back(L" ");

    REAL lineStep = (REAL)fontPx * 1.34f;
    std::vector<GraphicsPath*> paths;
    REAL widest = 0.0f;
    for (size_t i = 0; i < lines.size(); i++) {
        GraphicsPath* path = new GraphicsPath();
        RectF b;
        buildTextPath(*path, lines[i], fam, fontPx, (REAL)i * lineStep);
        path->GetBounds(&b);
        widest = std::max(widest, b.Width);
        paths.push_back(path);
    }
    // Every line is centred on the same axis, like the game's native subtitles.
    RectF all(1e9f, 1e9f, -1e9f, -1e9f);
    for (size_t i = 0; i < paths.size(); i++) {
        RectF b;
        paths[i]->GetBounds(&b);
        Matrix shift;
        shift.Translate((widest - b.Width) * 0.5f - b.X, 0.0f);
        paths[i]->Transform(&shift);
        paths[i]->GetBounds(&b);
        all.X = std::min(all.X, b.X);
        all.Y = std::min(all.Y, b.Y);
        all.Width = std::max(all.Width, b.X + b.Width);
        all.Height = std::max(all.Height, b.Y + b.Height);
    }
    REAL inkW = std::max(1.0f, all.Width - all.X);
    REAL inkH = std::max(1.0f, all.Height - all.Y);
    int textPadX = (int)(fontPx * 0.45f + 0.5f);
    int textPadY = (int)(fontPx * 0.36f + 0.5f);
    // The plate extends beyond the text padding, so the glyphs get breathing
    // room and the darkening never hugs the outline like an old solid box.
    int extraX = backing > 0 ? (int)(fontPx * 0.82f + 0.5f) : 0;
    int extraY = backing > 0 ? (int)(fontPx * 0.42f + 0.5f) : 0;
    int padX = textPadX + extraX;
    int padY = textPadY + extraY;
    int bw = (int)std::ceil(inkW) + padX * 2;
    int bh = (int)std::ceil(inkH) + padY * 2;

    box->w = bw;
    box->h = bh;
    box->bmp = new Bitmap(bw, bh, PixelFormat32bppPARGB);
    Graphics g(box->bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    g.SetCompositingQuality(CompositingQualityHighQuality);
    g.Clear(Color(0, 0, 0, 0));

    if (backing > 0) {
        BYTE a = (BYTE)((backing * 255 + 50) / 100);
        REAL rad = (REAL)fontPx * 0.34f;
        GraphicsPath platePath;
        addRoundRect(platePath, RectF(0.5f, 0.5f, (REAL)bw - 1.0f, (REAL)bh - 1.0f), rad);
        SolidBrush plate(Color(a, 10, 10, 13));
        g.FillPath(&plate, &platePath);
    }

    g.TranslateTransform((REAL)padX - all.X, (REAL)padY - all.Y);

    if (outline >= 1) {
        // Faint dark halo sitting slightly low.
        GraphicsState gs = g.Save();
        g.TranslateTransform(0.0f, fontPx * (outline >= 2 ? 0.06f : 0.04f));
        Pen halo(Color(outline >= 2 ? 98 : 66, 8, 7, 8), (REAL)fontPx * (outline >= 2 ? 0.235f : 0.15f));
        halo.SetLineJoin(LineJoinRound);
        for (size_t i = 0; i < paths.size(); i++) g.DrawPath(&halo, paths[i]);
        g.Restore(gs);
        // Dark edge around the warm-white fill (#EFEFEF).
        Pen edge(Color(250, 14, 12, 10), (REAL)fontPx * (outline >= 2 ? 0.16f : 0.105f));
        edge.SetLineJoin(LineJoinRound);
        for (size_t i = 0; i < paths.size(); i++) g.DrawPath(&edge, paths[i]);
    }
    SolidBrush fg(Color(255, 239, 239, 239));
    for (size_t i = 0; i < paths.size(); i++) {
        g.FillPath(&fg, paths[i]);
        delete paths[i];
    }
    return box;
}

static int getPngClsid(CLSID* clsid)
{
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (!size) return -1;
    ImageCodecInfo* info = (ImageCodecInfo*)malloc(size);
    if (!info) return -1;
    GetImageEncoders(num, size, info);
    int found = -1;
    for (UINT i = 0; i < num; i++) {
        if (wcscmp(info[i].MimeType, L"image/png") == 0) { *clsid = info[i].Clsid; found = 0; break; }
    }
    free(info);
    return found;
}

// ---------------------------------------------------------------------------
// Overlay mode
// ---------------------------------------------------------------------------

static bool process_has_window(DWORD pid)
{
    struct Ctx { DWORD pid; bool found; } ctx = { pid, false };
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        Ctx* c = (Ctx*)lp;
        DWORD wpid = 0;
        GetWindowThreadProcessId(h, &wpid);
        if (wpid == c->pid && IsWindowVisible(h)) { c->found = true; return FALSE; }
        return TRUE;
    }, (LPARAM)&ctx);
    return ctx.found;
}

struct MonitorBox {
    int left = 0, top = 0, width = 1920, height = 1080;
};

// The game may sit on any monitor. Find its visible top-level window and use
// that monitor's rectangle for layout instead of the primary screen metrics.
static bool game_monitor(DWORD pid, MonitorBox& out)
{
    struct Ctx { DWORD pid; HWND found; } ctx = { pid, NULL };
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        Ctx* c = (Ctx*)lp;
        DWORD wpid = 0;
        GetWindowThreadProcessId(h, &wpid);
        if (wpid == c->pid && IsWindowVisible(h)) { c->found = h; return FALSE; }
        return TRUE;
    }, (LPARAM)&ctx);
    if (!ctx.found) return false;
    HMONITOR mon = MonitorFromWindow(ctx.found, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = { sizeof(mi) };
    if (!mon || !GetMonitorInfoW(mon, &mi)) return false;
    out.left = mi.rcMonitor.left;
    out.top = mi.rcMonitor.top;
    out.width = mi.rcMonitor.right - mi.rcMonitor.left;
    out.height = mi.rcMonitor.bottom - mi.rcMonitor.top;
    return out.width > 0 && out.height > 0;
}

static DWORD foreground_pid(void)
{
    DWORD pid = 0;
    HWND h = GetForegroundWindow();
    if (h) GetWindowThreadProcessId(h, &pid);
    return pid;
}

struct State {
    HWND hwnd = nullptr;
    HANDLE mapping = nullptr;
    VsubShared* sh = nullptr;
    Box* box = nullptr;
    uint32_t seenSerial = 0;
    std::wstring text;
    ULONGLONG start = 0;
    uint32_t durationMs = 0;
    bool shown = false;
    MonitorBox mon;
    SubtitleSettings settings;
    int fontPx = 31;
    int maxTextW = 1459;
    int bottomMargin = 135;
};

static void computeLayout(State& st)
{
    int base = (int)(st.mon.height * 0.029f + 0.5f);
    if (base < 24) base = 24;
    int px = (base * st.settings.fontScale + 50) / 100;
    if (px < 12) px = 12;
    st.fontPx = px;
    st.maxTextW = std::max(80, (int)(st.mon.width * 0.76f));
    st.bottomMargin = (int)(((long long)st.mon.height * st.settings.bottomTenths + 500) / 1000);
}

static Box* buildCurrentBox(const State& st)
{
    return renderBox(st.text, st.fontPx, st.maxTextW, st.settings.outline, st.settings.backing);
}

static void hide(State& st)
{
    if (st.shown && st.hwnd) {
        ShowWindow(st.hwnd, SW_HIDE);
        st.shown = false;
    }
}

// Compute where the subtitle bitmap lands on the game's monitor. Horizontal
// anchor is a percentage of monitor width; bottom margin is a percentage of
// monitor height. The whole box is clamped so no text can leave the monitor.
static POINT overlayOrigin(const State& st)
{
    int center = st.mon.left + (int)llround((double)st.mon.width * st.settings.posX / 100.0);
    int x = center - st.box->w / 2;
    int maxX = st.mon.left + std::max(0, st.mon.width - st.box->w);
    if (x < st.mon.left) x = st.mon.left;
    if (x > maxX) x = maxX;
    int y = st.mon.top + st.mon.height - st.bottomMargin - st.box->h;
    int maxY = st.mon.top + std::max(0, st.mon.height - st.box->h);
    if (y < st.mon.top) y = st.mon.top;
    if (y > maxY) y = maxY;
    POINT p = { x, y };
    return p;
}

static void present(State& st, BYTE alpha)
{
    if (!st.box || !st.box->bmp) return;
    HDC screenDC = GetDC(NULL);
    HDC memDC = CreateCompatibleDC(screenDC);
    HBITMAP hbm = NULL;
    if (st.box->bmp->GetHBITMAP(Color(0, 0, 0, 0), &hbm) != Ok || !hbm) {
        DeleteDC(memDC); ReleaseDC(NULL, screenDC); return;
    }
    HGDIOBJ old = SelectObject(memDC, hbm);
    POINT dst = overlayOrigin(st);
    POINT src = { 0, 0 };
    SIZE size = { st.box->w, st.box->h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA };
    UpdateLayeredWindow(st.hwnd, screenDC, &dst, &size, memDC, &src, 0, &bf, ULW_ALPHA);
    SelectObject(memDC, old);
    DeleteObject(hbm);
    DeleteDC(memDC);
    ReleaseDC(NULL, screenDC);
    if (!st.shown) {
        ShowWindow(st.hwnd, SW_SHOWNOACTIVATE);
        st.shown = true;
    }
}

static LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(h, msg, w, l);
}

static bool readShared(VsubShared* sh, uint32_t& serial, uint32_t& eventId, uint32_t& disp, std::wstring& text)
{
    for (int tries = 0; tries < 3; tries++) {
        LONG s1 = sh->seq;
        if (s1 & 1) { Sleep(0); continue; }
        MemoryBarrier();
        serial = sh->serial;
        eventId = sh->eventId;
        disp = sh->displayMs;
        wchar_t tmp[512];
        wmemcpy(tmp, sh->text, 511);
        tmp[511] = 0;
        MemoryBarrier();
        LONG s2 = sh->seq;
        if (s1 == s2 && !(s2 & 1)) { text = tmp; return true; }
    }
    return false;
}

static int runOverlay(HINSTANCE hInst)
{
    State st;
    st.hwnd = NULL;
    st.mon = MonitorBox();
    if (!game_monitor(g_pid, st.mon)) {
        st.mon.left = 0; st.mon.top = 0;
        st.mon.width = GetSystemMetrics(SM_CXSCREEN);
        st.mon.height = GetSystemMetrics(SM_CYSCREEN);
    }
    st.settings = loadSettings(config_path());
    computeLayout(st);

    wchar_t name[128];
    _snwprintf(name, 127, L"Local\\SilverVoiceSubtitle_%lu", (unsigned long)g_pid);
    st.mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
    if (!st.mapping) return 3;
    st.sh = (VsubShared*)MapViewOfFile(st.mapping, FILE_MAP_READ, 0, 0, sizeof(VsubShared));
    if (!st.sh) { CloseHandle(st.mapping); return 4; }

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kWndClass;
    wc.hCursor = NULL;
    wc.hbrBackground = NULL;
    RegisterClassExW(&wc);
    st.hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kWndClass, L"SilverVoiceSubtitle", WS_POPUP, 0, 0, 1, 1, NULL, NULL, hInst, NULL);
    if (!st.hwnd) { UnmapViewOfFile(st.sh); CloseHandle(st.mapping); return 5; }

    ULONGLONG launched = GetTickCount64();
    ULONGLONG lastAliveCheck = launched;
    ULONGLONG lastMonitorCheck = 0;
    ULONGLONG lastSettingsCheck = 0;
    bool alive = true;
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) goto done;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        ULONGLONG now = GetTickCount64();
        if (now - lastAliveCheck > 500) {
            lastAliveCheck = now;
            alive = process_has_window(g_pid);
            if (!alive && now - launched > 15000) break;
        }
        // The game window may not exist yet when UE4SS starts this overlay.
        // Keep looking for the real game monitor and follow it if it changes.
        if (now - lastMonitorCheck > 250) {
            lastMonitorCheck = now;
            MonitorBox probe;
            if (game_monitor(g_pid, probe) &&
                (probe.left != st.mon.left || probe.top != st.mon.top ||
                 probe.width != st.mon.width || probe.height != st.mon.height)) {
                st.mon = probe;
                computeLayout(st);
                if (st.box && !st.text.empty()) {
                    delete st.box;
                    st.box = buildCurrentBox(st);
                }
            }
        }
        // The settings window saves settings.ini atomically. Reload it often
        // and restyle the currently visible cue without waiting for the next cue.
        if (now - lastSettingsCheck > 180) {
            lastSettingsCheck = now;
            SubtitleSettings ns = loadSettings(config_path());
            if (!sameSettings(ns, st.settings)) {
                st.settings = ns;
                computeLayout(st);
                if (st.box && !st.text.empty()) {
                    delete st.box;
                    st.box = buildCurrentBox(st);
                }
            }
        }
        uint32_t serial = 0, eventId = 0, disp = 0;
        std::wstring text;
        if (readShared(st.sh, serial, eventId, disp, text) && serial != 0 && serial != st.seenSerial) {
            st.seenSerial = serial;
            st.text = text;
            st.durationMs = disp;
            if (st.durationMs < 800) st.durationMs = 800;
            if (st.durationMs > 30000) st.durationMs = 30000;
            st.start = now;
            delete st.box;
            st.box = buildCurrentBox(st);
        }
        if (st.box && st.start) {
            if (!g_force && foreground_pid() != g_pid) {
                hide(st);
            } else {
                ULONGLONG elapsed = now - st.start;
                if (elapsed >= st.durationMs) {
                    hide(st);
                    delete st.box; st.box = nullptr; st.start = 0;
                } else {
                    const double fadeIn = 140.0, fadeOut = 380.0;
                    double a = 1.0;
                    if (elapsed < fadeIn) a = elapsed / fadeIn;
                    double left = (double)st.durationMs - (double)elapsed;
                    if (left < fadeOut) a = std::min(a, left / fadeOut);
                    if (a < 0) a = 0; if (a > 1) a = 1;
                    present(st, (BYTE)(a * 255.0 + 0.5));
                }
            }
        }
        Sleep(14);
    }
done:
    hide(st);
    delete st.box;
    if (st.sh) UnmapViewOfFile(st.sh);
    if (st.mapping) CloseHandle(st.mapping);
    DestroyWindow(st.hwnd);
    return 0;
}

static int runDump(int argc, wchar_t** argv)
{
    if (argc < 6) return 2;
    std::wstring text = argv[3];
    int fontPx = _wtoi(argv[4]);
    int maxTextW = _wtoi(argv[5]);
    int outline = 1;
    int backing = 0;
    if (argc >= 7) outline = _wtoi(argv[6]);
    if (argc >= 8) backing = _wtoi(argv[7]);
    Box* box = renderBox(text, fontPx, maxTextW, outline, backing);
    CLSID png;
    bool ok = getPngClsid(&png) == 0 && box->bmp->Save(argv[2], &png, NULL) == Ok;
    fwprintf(stdout, L"dump ok=%d box=%dx%d outline=%d backing=%d\n", ok ? 1 : 0, box->w, box->h, outline, backing);
    delete box;
    return ok ? 0 : 1;
}

// ---------------------------------------------------------------------------
// Settings window (GDI+ custom-drawn, same static executable)
// ---------------------------------------------------------------------------

static const int kUIW = 1200;
static const int kUIH = 620;
static const int kSliderCount = 5;
// Left: a true 16:9 frame of the game with the live subtitle drawn over it.
// Right: a quiet instrument panel with two groups of controls. Footer: status
// and three actions. The preview maps percentages over the same rectangle as
// the game monitor, so positions read the same way as in the real overlay.
static const RectF kPreviewCard(36.0f, 132.0f, 672.0f, 378.0f);
static const RectF kControlPanel(732.0f, 132.0f, 432.0f, 378.0f);
static const REAL kTrackX0 = 760.0f;
static const REAL kTrackX1 = 1136.0f;
static const int kSliderLabelY[kSliderCount] = { 174, 230, 286, 390, 446 };
static const int kSliderTrackY[kSliderCount] = { 212, 268, 324, 428, 484 };
// Voice-language subtitle switches sit in the quiet top row, between the
// wordmark and the version capsule, so the control panel keeps its spacing.
static const int kLangChipX = 782;
static const int kLangChipY = 29;
static const int kLangChipW = 50;
static const int kLangChipH = 26;
static const int kLangChipGap = 6;
// Independent subtitle DISPLAY language (single choice): Chinese reviewed
// listening text, or the game's official Japanese / English / Korean text.
// It sits as a second quiet row under the voice-pack filters.
static const int kDisplayChipX = 782;
static const int kDisplayChipY = 81;
static const int kDisplayChipW = 50;
static const int kDisplayChipH = 26;
static const int kDisplayChipGap = 6;
static const int kBtnY = 536;
static const int kBtnH = 48;
static const int kBtnCloseX = 760;
static const int kBtnCloseW = 72;
static const int kBtnResetX = 844;
static const int kBtnResetW = 128;
static const int kBtnSaveX = 984;
static const int kBtnSaveW = 180;
static const int kBtnAtlasX = 620;
static const int kBtnAtlasW = 124;
static const REAL kWinCloseCX = 1152.0f;
static const REAL kWinCloseCY = 50.0f;
static const REAL kWinCloseR = 18.0f;
// The close confirmation is drawn inside the same frosted window, not as a
// native message box, so it keeps the same typography and button feedback.
static const REAL kModalX = 340.0f;
static const REAL kModalY = 152.0f;
static const REAL kModalW = 520.0f;
static const REAL kModalH = 318.0f;
static const int kModalBtnY = 386;
static const int kModalBtnH = 48;
static const int kModalCancelX = 370;
static const int kModalCancelW = 108;
static const int kModalMinX = 490;
static const int kModalMinW = 148;
static const int kModalCloseX = 650;
static const int kModalCloseW = 166;
static const wchar_t* kUiVersion = L"v1.0.0";

// Voice Atlas layout. The catalogue shows all companions at once, with the two
// protagonist voice sets kept in their own smaller row below. The detail view
// is a master/detail browser: voice categories on the left, readable lines on
// the right with wheel/keyboard scrolling.
static const int kAtlasBackX = 962;
static const int kAtlasBackY = 29;
static const int kAtlasBackW = 148;
static const int kAtlasBackH = 38;
static const int kAtlasGridX = 46;
static const int kAtlasGridY = 160;
static const int kAtlasCardW = 268;
static const int kAtlasCardH = 58;
static const int kAtlasCardGapX = 11;
static const int kAtlasCardGapY = 4;
static const int kAtlasGridCols = 4;
static const int kAtlasSpecialY = 498;
static const REAL kAtlasLeftX = 46.0f;
static const REAL kAtlasTopY = 132.0f;
static const REAL kAtlasLeftW = 274.0f;
static const REAL kAtlasRightX = 334.0f;
static const REAL kAtlasRightW = 818.0f;
static const REAL kAtlasPaneH = 460.0f;
static const REAL kAtlasLinesTop = 210.0f;
static const REAL kAtlasLinesBottom = 568.0f;
static const REAL kAtlasLinesLeft = 364.0f;
static const REAL kAtlasLinesRight = 1124.0f;
static const int kAtlasCatX = 70;
static const int kAtlasCatY = 282;
static const int kAtlasCatW = 226;
static const int kAtlasCatH = 32;
static const int kAtlasCatPitch = 38;
// Footer help bar: stays visible on both the roster and the detail pages.
static const REAL kAtlasNoticeX = 46.0f;
static const REAL kAtlasNoticeY = 562.0f;
static const REAL kAtlasNoticeW = 1108.0f;
static const REAL kAtlasNoticeH = 52.0f;
static const int kAtlasEditX = 982;
static const int kAtlasEditY = 570;
static const int kAtlasEditW = 156;
static const int kAtlasEditH = 36;

struct UiState {
    SubtitleSettings s;
    SubtitleSettings saved;
    bool dirty = false;
    int activeSlider = -1;
    int hoverButton = -1;
    int hoverSlider = -1;
    int hoverLang = -1;
    int pressedLang = -1;
    int hoverDisplay = -1;
    int pressedDisplay = -1;
    bool hoverWinClose = false;
    int hoverModal = -1;
    int pressedButton = -1;
    int pressedModal = -1;
    bool confirmClose = false;
    // 0 = none, 1 = defaults restored, 2 = saved. The short-lived value is a
    // visible acknowledgement after a click, separate from the dirty state.
    int feedback = 0;
    ULONGLONG feedbackUntil = 0;
    bool trackingMouse = false;
    double scale = 1.0;
    std::wstring status;
    bool statusError = false;
    // Voice Atlas overlay. Settings below stay untouched while browsing.
    bool atlasOpen = false;
    int atlasChar = -1;       // -1 = character index; >=0 = detail view of g_atlas[atlasChar]
    int atlasCat = 0;
    int atlasHoverCard = -1;
    int atlasPressedCard = -1;
    int atlasHoverCat = -1;
    int atlasPressedCat = -1;
    bool atlasHoverBack = false;
    bool atlasPressedBack = false;
    bool atlasHoverEdit = false;
    bool atlasPressedEdit = false;
    int atlasScroll = 0;
    int atlasMaxScroll = 0;
};

static const wchar_t* langLabel(int idx)
{
    switch (idx) {
        case 0: return L"日配";
        case 1: return L"中配";
        case 2: return L"英配";
        default: return L"韩配";
    }
}

static bool* langSetting(SubtitleSettings& s, int idx)
{
    switch (idx) {
        case 0: return &s.langJa;
        case 1: return &s.langZh;
        case 2: return &s.langEn;
        default: return &s.langKo;
    }
}

static bool langEnabled(const SubtitleSettings& s, int idx)
{
    switch (idx) {
        case 0: return s.langJa;
        case 1: return s.langZh;
        case 2: return s.langEn;
        default: return s.langKo;
    }
}

static const wchar_t* displayLabel(int idx)
{
    switch (idx) {
        case 0: return L"中";
        case 1: return L"日";
        case 2: return L"英";
        default: return L"韩";
    }
}

static int displayLangIndex(const SubtitleSettings& s)
{
    for (int i = 0; i < 4; i++) if (s.displayLang == kDisplayCodes[i]) return i;
    return 0;
}

static UiState* g_ui = nullptr;

static const wchar_t* sliderLabel(int idx)
{
    switch (idx) {
        case 0: return L"字幕字号";
        case 1: return L"文字描边";
        case 2: return L"背景暗化";
        case 3: return L"水平位置";
        default: return L"垂直位置（距底部）";
    }
}

static void sliderSpec(int idx, int& lo, int& hi, int& step)
{
    switch (idx) {
        case 0: lo = 70;  hi = 200; step = 5; break;
        case 1: lo = 0;   hi = 2;   step = 1; break;
        case 2: lo = 0;   hi = 100; step = 5; break;
        case 3: lo = 0;   hi = 100; step = 1; break;
        default: lo = 0;  hi = 900; step = 5; break;
    }
}

static int sliderValue(const SubtitleSettings& s, int idx)
{
    switch (idx) {
        case 0: return s.fontScale;
        case 1: return s.outline;
        case 2: return s.backing;
        case 3: return s.posX;
        default: return s.bottomTenths;
    }
}

static void setSliderValue(SubtitleSettings& s, int idx, int v)
{
    switch (idx) {
        case 0: s.fontScale = v; break;
        case 1: s.outline = v; break;
        case 2: s.backing = v; break;
        case 3: s.posX = v; break;
        default: s.bottomTenths = v; break;
    }
}

static std::wstring sliderValueText(const SubtitleSettings& s, int idx)
{
    wchar_t buf[64];
    switch (idx) {
        case 0: _snwprintf(buf, 63, L"%d%%", s.fontScale); break;
        case 1: _snwprintf(buf, 63, L"%d  ·  %s", s.outline, s.outline == 0 ? L"关闭" : (s.outline == 1 ? L"细描边" : L"加粗")); break;
        case 2: _snwprintf(buf, 63, L"%d%%", s.backing); break;
        case 3:
            if (s.posX == 50) _snwprintf(buf, 63, L"50%%  ·  居中");
            else if (s.posX == 0) _snwprintf(buf, 63, L"0%%  ·  靠左");
            else if (s.posX == 100) _snwprintf(buf, 63, L"100%%  ·  靠右");
            else _snwprintf(buf, 63, L"%d%%", s.posX);
            break;
        default: _snwprintf(buf, 63, L"%.1f%%", s.bottomTenths / 10.0); break;
    }
    return buf;
}

// Display type is a transitional serif where one is installed; body copy stays
// on the same clean sans used by the subtitle preview.
static FontFamily* uiSerifFamily()
{
    static FontFamily* fam = nullptr;
    if (!fam) {
        static const wchar_t* families[] = { L"Noto Serif SC", L"SimSun", L"Microsoft YaHei UI", L"Georgia" };
        for (int i = 0; i < 4; i++) {
            FontFamily* f = new FontFamily(families[i]);
            if (f->IsAvailable()) { fam = f; break; }
            delete f;
        }
        if (!fam) fam = new FontFamily(L"Arial");
    }
    return fam;
}

static FontFamily* uiSansFamily()
{
    return subtitle_family();
}

static void uiText(Graphics& g, const std::wstring& s, REAL px, int style, Color col,
                   REAL x, REAL y, REAL w, REAL h, StringAlignment align = StringAlignmentNear,
                   FontFamily* fam = nullptr)
{
    Font font(fam ? fam : uiSansFamily(), px, style, UnitPixel);
    SolidBrush br(col);
    StringFormat fmt;
    fmt.SetAlignment(align);
    fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    fmt.SetTrimming(StringTrimmingNone);
    g.DrawString(s.c_str(), (INT)s.size(), &font, RectF(x, y, w, h), &fmt, &br);
}

static Color rgba(BYTE r, BYTE g, BYTE b, BYTE a = 255)
{
    return Color(a, r, g, b);
}

#define IDR_UI_BACKDROP 101
#define IDR_UI_GAME_FRAME 102

// The settings artwork is compiled into the executable as RCDATA so the mod
// stays a single self-contained settings.exe. GDI+ decodes the JPEG streams.
static Bitmap* bitmapFromResource(int resourceId)
{
    HRSRC res = FindResourceW(NULL, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    if (!res) return nullptr;
    DWORD bytes = SizeofResource(NULL, res);
    HGLOBAL loaded = LoadResource(NULL, res);
    void* data = loaded ? LockResource(loaded) : nullptr;
    if (!data || bytes == 0) return nullptr;
    HGLOBAL copy = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!copy) return nullptr;
    void* dst = GlobalLock(copy);
    if (!dst) { GlobalFree(copy); return nullptr; }
    memcpy(dst, data, bytes);
    GlobalUnlock(copy);
    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(copy, TRUE, &stream)) || !stream) {
        GlobalFree(copy);
        return nullptr;
    }
    Bitmap* decoded = Bitmap::FromStream(stream, FALSE);
    Bitmap* result = nullptr;
    if (decoded && decoded->GetLastStatus() == Ok) {
        result = decoded->Clone(0, 0, (INT)decoded->GetWidth(), (INT)decoded->GetHeight(), PixelFormat32bppPARGB);
    }
    delete decoded;
    stream->Release();
    return result;
}

static Bitmap* uiBackdrop()
{
    static Bitmap* cached = nullptr;
    static bool tried = false;
    if (!tried) { tried = true; cached = bitmapFromResource(IDR_UI_BACKDROP); }
    return cached;
}

static Bitmap* uiGameFrame()
{
    static Bitmap* cached = nullptr;
    static bool tried = false;
    if (!tried) { tried = true; cached = bitmapFromResource(IDR_UI_GAME_FRAME); }
    return cached;
}

// ---------------------------------------------------------------------------
// Voice Atlas (read-only companion data: voice_atlas.tsv next to the exe)
// ---------------------------------------------------------------------------

struct AtlasCategory {
    std::wstring key;
    std::wstring label;
    std::vector<std::wstring> lines;
    // Chinese-dub media id for each raw row; cleared after edits are merged.
    std::vector<std::wstring> lineKeys;
};

struct AtlasChar {
    std::wstring code;
    std::wstring name;
    std::wstring role;
    bool protagonist = false;
    std::vector<AtlasCategory> cats;
    int recordings = 0;
    int totalLines() const
    {
        int n = 0;
        for (size_t i = 0; i < cats.size(); i++) n += (int)cats[i].lines.size();
        return n;
    }
};

static std::vector<AtlasChar> g_atlas;
static bool g_atlasTried = false;

static std::wstring utf8ToWide(const std::string& s)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), NULL, 0);
    if (n <= 0) return std::wstring();
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n);
    return out;
}

// A player may edit subs.tsv by hand. Every generated atlas row remembers
// which zh recording it corresponds to, so a corrected zh line also shows up
// in the atlas the next time this settings window starts.
static std::unordered_map<std::wstring, std::wstring> loadZhSubtitleEdits()
{
    std::unordered_map<std::wstring, std::wstring> edits;
    std::wstring path = module_dir() + L"\\subs.tsv";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return edits;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > 16 * 1024 * 1024) { fclose(f); return edits; }
    std::string raw((size_t)size, '\0');
    size_t got = fread(&raw[0], 1, (size_t)size, f);
    fclose(f);
    raw.resize(got);
    if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF &&
        (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
        raw.erase(0, 3);
    }
    size_t start = 0;
    while (start < raw.size()) {
        size_t end = raw.find('\n', start);
        if (end == std::string::npos) end = raw.size();
        std::string line = raw.substr(start, end - start);
        start = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> col;
        size_t p = 0;
        for (;;) {
            size_t tab = line.find('\t', p);
            if (tab == std::string::npos) { col.push_back(line.substr(p)); break; }
            col.push_back(line.substr(p, tab - p));
            p = tab + 1;
        }
        if (col.size() >= 5 && col[0] == "zh" && !col[2].empty() && !col[4].empty()) {
            edits[utf8ToWide(col[2])] = utf8ToWide(col[4]);
        }
    }
    return edits;
}

static bool loadVoiceAtlas()
{
    if (g_atlasTried) return !g_atlas.empty();
    g_atlasTried = true;
    std::wstring path = module_dir() + L"\\voice_atlas.tsv";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > 8 * 1024 * 1024) { fclose(f); return false; }
    std::string raw((size_t)size, '\0');
    size_t got = fread(&raw[0], 1, (size_t)size, f);
    fclose(f);
    raw.resize(got);
    if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF &&
        (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
        raw.erase(0, 3);
    }
    size_t start = 0;
    while (start < raw.size()) {
        size_t end = raw.find('\n', start);
        if (end == std::string::npos) end = raw.size();
        std::string line = raw.substr(start, end - start);
        start = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> col;
        size_t p = 0;
        for (;;) {
            size_t tab = line.find('\t', p);
            if (tab == std::string::npos) { col.push_back(line.substr(p)); break; }
            col.push_back(line.substr(p, tab - p));
            p = tab + 1;
        }
        if (col.size() < 7) continue;
        const std::string& code = col[0];
        AtlasChar* ch = nullptr;
        if (!g_atlas.empty() && g_atlas.back().code == utf8ToWide(code)) ch = &g_atlas.back();
        if (!ch) {
            // Characters arrive grouped in the generated file. Find by code in
            // case a future hand-edited file interleaves rows.
            std::wstring wcode = utf8ToWide(code);
            for (size_t i = 0; i < g_atlas.size(); i++)
                if (g_atlas[i].code == wcode) { ch = &g_atlas[i]; break; }
            if (!ch) {
                g_atlas.push_back(AtlasChar());
                ch = &g_atlas.back();
                ch->code = wcode;
                ch->name = utf8ToWide(col[1]);
                ch->role = utf8ToWide(col[2]);
                ch->protagonist = col[3] == "protagonist";
            }
        }
        std::wstring wkey = utf8ToWide(col[4]);
        if (ch->cats.empty() || ch->cats.back().key != wkey) {
            AtlasCategory cat;
            cat.key = wkey;
            cat.label = utf8ToWide(col[5]);
            ch->cats.push_back(cat);
        }
        ch->recordings++;
        std::wstring wtxt = utf8ToWide(col[6]);
        std::vector<std::wstring>& lines = ch->cats.back().lines;
        lines.push_back(wtxt);
        ch->cats.back().lineKeys.push_back(col.size() >= 8 ? utf8ToWide(col[7]) : std::wstring());
    }
    // Bring in the player's zh text edits, then collapse identical entries.
    // Keeping raw rows until now avoids leaving a stale duplicate behind.
    std::unordered_map<std::wstring, std::wstring> edits = loadZhSubtitleEdits();
    for (size_t ci = 0; ci < g_atlas.size(); ci++) {
        for (size_t ki = 0; ki < g_atlas[ci].cats.size(); ki++) {
            AtlasCategory& cat = g_atlas[ci].cats[ki];
            std::vector<std::wstring> merged;
            for (size_t li = 0; li < cat.lines.size(); li++) {
                std::wstring wtxt = cat.lines[li];
                if (li < cat.lineKeys.size() && !cat.lineKeys[li].empty()) {
                    auto it = edits.find(cat.lineKeys[li]);
                    if (it != edits.end()) wtxt = it->second;
                }
                if (std::find(merged.begin(), merged.end(), wtxt) == merged.end()) merged.push_back(wtxt);
            }
            cat.lines.swap(merged);
            cat.lineKeys.clear();
        }
    }
    return !g_atlas.empty();
}

// Compact voice-language switch: filled brass means "show subtitles for this
// voice pack", frosted outline means muted. It uses the same inlaid materials
// as the sliders and buttons instead of a separate control style.
static void drawChoiceChip(Graphics& g, REAL x, REAL y, REAL w, REAL h,
                           const wchar_t* label, bool on, bool hover, bool pressed)
{
    const REAL sink = pressed ? 1.0f : 0.0f;
    GraphicsPath path;
    addRoundRect(path, RectF(x, y + sink, w, h), h * 0.5f);
    if (on) {
        Color top = pressed ? rgba(139, 91, 40, 235) : (hover ? rgba(205, 151, 82, 242) : rgba(184, 129, 65, 236));
        Color bottom = pressed ? rgba(156, 104, 49, 240) : (hover ? rgba(175, 120, 58, 244) : rgba(153, 101, 46, 240));
        LinearGradientBrush fill(PointF(0.0f, y), PointF(0.0f, y + h), top, bottom);
        g.FillPath(&fill, &path);
        Pen rim(rgba(255, 240, 210, pressed ? 90 : 132), 1.0f);
        g.DrawPath(&rim, &path);
    } else {
        Color fillCol = pressed ? rgba(226, 208, 183, 190) : (hover ? rgba(255, 252, 246, 190) : rgba(255, 250, 244, 122));
        SolidBrush fill(fillCol);
        g.FillPath(&fill, &path);
        Pen rim(rgba(108, 71, 40, hover ? 176 : 122), hover ? 1.25f : 1.0f);
        g.DrawPath(&rim, &path);
    }
    Color ink = on ? rgba(255, 250, 238, 252) : rgba(85, 53, 30, hover ? 252 : 232);
    uiText(g, label, 12.4f, FontStyleBold, ink, x, y + sink, w, h, StringAlignmentCenter);
}

static void drawLangChip(Graphics& g, int idx, bool on, bool hover, bool pressed)
{
    drawChoiceChip(g, (REAL)(kLangChipX + idx * (kLangChipW + kLangChipGap)),
                   (REAL)kLangChipY, (REAL)kLangChipW, (REAL)kLangChipH,
                   langLabel(idx), on, hover, pressed);
}

static void drawDisplayChip(Graphics& g, int idx, bool on, bool hover, bool pressed)
{
    drawChoiceChip(g, (REAL)(kDisplayChipX + idx * (kDisplayChipW + kDisplayChipGap)),
                   (REAL)kDisplayChipY, (REAL)kDisplayChipW, (REAL)kDisplayChipH,
                   displayLabel(idx), on, hover, pressed);
}

static void drawSlider(Graphics& g, const UiState& ui, int idx)
{
    int lo, hi, step;
    sliderSpec(idx, lo, hi, step);
    int v = clampInt(sliderValue(ui.s, idx), lo, hi);
    REAL frac = hi == lo ? 0.0f : (REAL)(v - lo) / (REAL)(hi - lo);
    bool hover = ui.hoverSlider == idx || ui.activeSlider == idx;
    REAL labelY = (REAL)kSliderLabelY[idx];
    REAL y = (REAL)kSliderTrackY[idx];
    REAL kx = kTrackX0 + (kTrackX1 - kTrackX0) * frac;

    uiText(g, sliderLabel(idx), 15.8f, FontStyleRegular,
           rgba(48, 35, 28, hover ? 255 : 238), kTrackX0, labelY, 240.0f, 26.0f);
    uiText(g, sliderValueText(ui.s, idx), 15.5f, FontStyleBold,
           rgba(102, 61, 24, hover ? 255 : 246), kTrackX0 + 180.0f, labelY,
           kTrackX1 - (kTrackX0 + 180.0f), 26.0f, StringAlignmentFar);

    Pen track(rgba(92, 62, 42, 58), 4.0f);
    track.SetStartCap(LineCapRound);
    track.SetEndCap(LineCapRound);
    g.DrawLine(&track, PointF(kTrackX0, y), PointF(kTrackX1, y));
    if (frac > 0.0f) {
        LinearGradientBrush brass(PointF(kTrackX0, y), PointF(kTrackX1, y),
                                  rgba(146, 85, 37), rgba(202, 137, 61));
        Pen fill(&brass, 4.0f);
        fill.SetStartCap(LineCapRound);
        fill.SetEndCap(LineCapRound);
        g.DrawLine(&fill, PointF(kTrackX0, y), PointF(kx, y));
    }

    // Ivory thumb on a hairline brass rim: reads like an inlaid knob rather
    // than a bright UI dot. The halo only wakes up on hover or drag.
    if (hover) {
        SolidBrush halo(rgba(205, 137, 55, 58));
        g.FillEllipse(&halo, kx - 18.0f, y - 18.0f, 36.0f, 36.0f);
    }
    SolidBrush drop(rgba(74, 40, 18, 78));
    g.FillEllipse(&drop, kx - 8.5f, y - 7.5f, 18.0f, 18.5f);
    SolidBrush knob(hover ? rgba(255, 252, 243) : rgba(255, 247, 229));
    g.FillEllipse(&knob, kx - 9.0f, y - 9.0f, 18.0f, 18.0f);
    Pen rim(rgba(145, 91, 40, 240), 1.4f);
    g.DrawEllipse(&rim, kx - 9.0f, y - 9.0f, 18.0f, 18.0f);
    SolidBrush inlay(rgba(156, 93, 38));
    g.FillEllipse(&inlay, kx - 2.6f, y - 2.6f, 5.2f, 5.2f);
}

static void drawButton(Graphics& g, int x, int y, int w, int h, const std::wstring& label, int kind,
                       bool hover, bool pressed = false, bool flash = false)
{
    RectF r((REAL)x, (REAL)y, (REAL)w, (REAL)h);
    const REAL sink = pressed ? 1.5f : 0.0f;
    GraphicsPath p;
    if (kind == 1) {
        // One primary action, lit like a small brass plate.
        if (flash) {
            GraphicsPath glow;
            addRoundRect(glow, RectF(r.X - 4.0f, r.Y - 2.0f, r.Width + 8.0f, r.Height + 10.0f), 17.0f);
            SolidBrush halo(rgba(255, 222, 148, 92));
            g.FillPath(&halo, &glow);
        }
        addRoundRect(p, RectF(r.X, r.Y + sink + (pressed ? 1.0f : 3.0f), r.Width, r.Height), 14.0f);
        SolidBrush shadow(rgba(82, 48, 22, pressed ? 42 : 66));
        g.FillPath(&shadow, &p);
        addRoundRect(p, RectF(r.X, r.Y + sink, r.Width, r.Height), 14.0f);
        Color top = pressed ? rgba(222, 173, 92) : (flash ? rgba(255, 233, 168) : (hover ? rgba(250, 219, 151) : rgba(241, 199, 119)));
        Color bottom = pressed ? rgba(185, 127, 58) : (flash ? rgba(238, 188, 99) : (hover ? rgba(228, 180, 97) : rgba(208, 152, 76)));
        LinearGradientBrush fill(PointF(0.0f, r.Y), PointF(0.0f, r.Y + r.Height),
                                 top, bottom);
        g.FillPath(&fill, &p);
        Pen sheen(rgba(255, 250, 235, pressed ? 95 : 150), 1.0f);
        g.DrawPath(&sheen, &p);
        uiText(g, label, 16.0f, FontStyleBold, rgba(37, 28, 17), (REAL)x, (REAL)y + sink + (pressed ? 1.0f : 0.0f), (REAL)w, (REAL)h, StringAlignmentCenter);
    } else if (kind == 2) {
        // Destructive confirmation action: warm terracotta, but still part of
        // the same brass-and-ivory family.
        addRoundRect(p, RectF(r.X, r.Y + sink + (pressed ? 1.0f : 3.0f), r.Width, r.Height), 14.0f);
        SolidBrush shadow(rgba(82, 38, 24, pressed ? 44 : 76));
        g.FillPath(&shadow, &p);
        addRoundRect(p, RectF(r.X, r.Y + sink, r.Width, r.Height), 14.0f);
        LinearGradientBrush fill(PointF(0.0f, r.Y), PointF(0.0f, r.Y + r.Height),
                                 pressed ? rgba(173, 84, 59) : (hover ? rgba(220, 125, 92) : rgba(196, 101, 73)),
                                 pressed ? rgba(137, 61, 43) : (hover ? rgba(170, 82, 57) : rgba(151, 69, 48)));
        g.FillPath(&fill, &p);
        Pen sheen(rgba(255, 225, 205, pressed ? 80 : 120), 1.0f);
        g.DrawPath(&sheen, &p);
        uiText(g, label, 16.0f, FontStyleBold, rgba(255, 248, 238), (REAL)x, (REAL)y + sink + (pressed ? 1.0f : 0.0f), (REAL)w, (REAL)h, StringAlignmentCenter);
    } else if (kind == 3) {
        // Shelf action: a soft frosted brass plate that sits between the quiet
        // secondary links and the single primary save button.
        addRoundRect(p, RectF(r.X, r.Y + sink + (pressed ? 1.0f : 2.0f), r.Width, r.Height), 14.0f);
        SolidBrush shadow(rgba(82, 51, 28, pressed ? 26 : 42));
        g.FillPath(&shadow, &p);
        addRoundRect(p, RectF(r.X, r.Y + sink, r.Width, r.Height), 14.0f);
        LinearGradientBrush fill(PointF(0.0f, r.Y), PointF(0.0f, r.Y + r.Height),
                                 pressed ? rgba(240, 219, 186, 224) : (hover ? rgba(255, 249, 236, 238) : rgba(255, 246, 229, 214)),
                                 pressed ? rgba(225, 193, 149, 224) : (hover ? rgba(246, 228, 196, 236) : rgba(244, 224, 190, 210)));
        g.FillPath(&fill, &p);
        Pen rim(rgba(146, 94, 43, hover ? 200 : 150), hover ? 1.35f : 1.0f);
        g.DrawPath(&rim, &p);
        SolidBrush mark(rgba(136, 86, 40, 238));
        const REAL cx = r.X + 21.0f, cy = r.Y + sink + r.Height * 0.5f;
        PointF gem[] = { PointF(cx, cy - 4.2f), PointF(cx + 4.2f, cy), PointF(cx, cy + 4.2f), PointF(cx - 4.2f, cy) };
        g.FillPolygon(&mark, gem, 4);
        uiText(g, label, 15.2f, FontStyleBold, rgba(74, 44, 23, 252),
               (REAL)x + 4.0f, (REAL)y + sink, (REAL)w, (REAL)h, StringAlignmentCenter);
    } else {
        // Secondary actions are quiet until pointed at.
        addRoundRect(p, RectF(r.X, r.Y + sink, r.Width, r.Height), 12.0f);
        if (flash) {
            GraphicsPath glow;
            addRoundRect(glow, RectF(r.X - 4.0f, r.Y - 2.0f, r.Width + 8.0f, r.Height + 8.0f), 15.0f);
            SolidBrush halo(rgba(255, 220, 151, 96));
            g.FillPath(&halo, &glow);
        }
        Color fillCol = pressed ? rgba(240, 211, 166, 206) : (flash ? rgba(255, 239, 199, 214) : (hover ? rgba(255, 252, 245, 176) : rgba(255, 249, 240, 94)));
        SolidBrush fill(fillCol);
        g.FillPath(&fill, &p);
        if (hover || pressed || flash) {
            Pen hoverRim(pressed ? rgba(132, 80, 38, 150) : (flash ? rgba(170, 112, 50, 140) : rgba(150, 104, 64, 56)), pressed ? 1.4f : 1.0f);
            g.DrawPath(&hoverRim, &p);
        }
        uiText(g, label, 15.2f, FontStyleRegular,
               (hover || pressed || flash) ? rgba(43, 30, 23, 255) : rgba(70, 53, 43, 232),
               (REAL)x, (REAL)y + sink, (REAL)w, (REAL)h, StringAlignmentCenter);
    }
}

static void drawModal(Graphics& g, const UiState& ui)
{
    // Scrim keeps the dialog unmistakably modal while letting the artwork show
    // through as a dimmed backdrop.
    SolidBrush scrim(rgba(39, 27, 22, 118));
    g.FillRectangle(&scrim, RectF(0.0f, 0.0f, (REAL)kUIW, (REAL)kUIH));

    const RectF card(kModalX, kModalY, kModalW, kModalH);
    GraphicsPath shadowPath;
    addRoundRect(shadowPath, RectF(card.X, card.Y + 10.0f, card.Width, card.Height), 26.0f);
    SolidBrush shadow(rgba(45, 26, 18, 88));
    g.FillPath(&shadow, &shadowPath);

    GraphicsPath cardPath;
    addRoundRect(cardPath, card, 24.0f);
    LinearGradientBrush fill(PointF(card.X, card.Y), PointF(card.X, card.Y + card.Height),
                             rgba(255, 252, 247, 253), rgba(252, 243, 231, 253));
    g.FillPath(&fill, &cardPath);
    Pen rim(rgba(255, 255, 255, 228), 1.4f);
    g.DrawPath(&rim, &cardPath);

    // A small brass-ringed exclamation mark is the only ornament.
    const REAL cx = kModalX + kModalW * 0.5f;
    SolidBrush medallion(rgba(244, 220, 176, 208));
    g.FillEllipse(&medallion, cx - 22.0f, kModalY + 22.0f, 44.0f, 44.0f);
    Pen medallionRim(rgba(154, 99, 45, 170), 1.4f);
    g.DrawEllipse(&medallionRim, cx - 22.0f, kModalY + 22.0f, 44.0f, 44.0f);
    uiText(g, L"!", 24.0f, FontStyleBold, rgba(106, 63, 27), cx - 22.0f, kModalY + 21.0f, 44.0f, 44.0f, StringAlignmentCenter, uiSerifFamily());

    uiText(g, L"要离开字幕设置吗？", 24.0f, FontStyleBold, rgba(42, 29, 23),
           card.X, kModalY + 74.0f, card.Width, 40.0f, StringAlignmentCenter, uiSerifFamily());
    uiText(g, L"最小化会保留当前设置，稍后从任务栏恢复即可。", 15.1f, FontStyleRegular, rgba(62, 45, 36, 244),
           card.X, kModalY + 118.0f, card.Width, 24.0f, StringAlignmentCenter);
    uiText(g, L"关闭应用会退出字幕设置，稍后可以重新打开。", 15.1f, FontStyleRegular, rgba(62, 45, 36, 244),
           card.X, kModalY + 143.0f, card.Width, 24.0f, StringAlignmentCenter);
    if (ui.dirty) {
        uiText(g, L"当前有未保存的更改，关闭应用前会再询问是否保存。", 13.2f, FontStyleRegular, rgba(133, 80, 31, 250),
               card.X, kModalY + 178.0f, card.Width, 22.0f, StringAlignmentCenter);
    } else {
        uiText(g, L"设置已保存，可以放心最小化或关闭。", 13.2f, FontStyleRegular, rgba(62, 96, 78, 238),
               card.X, kModalY + 178.0f, card.Width, 22.0f, StringAlignmentCenter);
    }
    Pen rule(rgba(94, 66, 48, 38), 1.0f);
    g.DrawLine(&rule, kModalX + 32.0f, kModalY + 214.0f, kModalX + kModalW - 32.0f, kModalY + 214.0f);

    drawButton(g, kModalCancelX, kModalBtnY, kModalCancelW, kModalBtnH, L"取消", 0,
               ui.hoverModal == 0, ui.pressedModal == 0);
    drawButton(g, kModalMinX, kModalBtnY, kModalMinW, kModalBtnH, L"最小化", 0,
               ui.hoverModal == 1, ui.pressedModal == 1);
    drawButton(g, kModalCloseX, kModalBtnY, kModalCloseW, kModalBtnH, L"关闭应用", 2,
               ui.hoverModal == 2, ui.pressedModal == 2);
}

// Last-resort look if the embedded artwork is ever missing from a custom build:
// an abstract dusk scene that still exercises the subtitle contrast.
// Preview copy follows the selected subtitle DISPLAY language. The Chinese
// sample stays the project's reviewed listening line (identical in old and new
// UI); the other three are the game's official localized lines for the same
// Cinderella greeting, shown here to demonstrate that display language is
// independent from which voice packs are switched on above.
static const wchar_t* previewSample(const SubtitleSettings& s)
{
    if (s.displayLang == "ja") return L"暗い所は苦手ですか？わたしの炎で照らしましょう。";
    if (s.displayLang == "en") return L"Afraid of the dark? I shall light the way for you.";
    if (s.displayLang == "ko") return L"어두운 게 싫으신가요? 제가 비춰 드릴게요";
    return L"真话与谎言，善意与伪饰……如今，我不会再被其所困。";
}

static void drawAbstractPreviewFallback(Graphics& g, const UiState& ui)
{
    const RectF& card = kPreviewCard;
    GraphicsPath clip;
    addRoundRect(clip, card, 24.0f);
    GraphicsState saved = g.Save();
    g.SetClip(&clip);

    const REAL x = card.X, y = card.Y;
    // An original procedural dusk scene, kept abstract on purpose: it is a
    // contrast test bed for the subtitle, not a fake screenshot.
    LinearGradientBrush sky(PointF(x, y), PointF(x, y + card.Height),
                            rgba(19, 31, 43), rgba(94, 61, 58));
    g.FillRectangle(&sky, card);

    // Low sun and its atmospheric halo.
    GraphicsPath haloPath;
    haloPath.AddEllipse(x + 170.0f, y + 106.0f, 300.0f, 300.0f);
    PathGradientBrush halo(&haloPath);
    halo.SetCenterColor(rgba(255, 214, 158, 118));
    Color haloEdge[] = { rgba(255, 214, 158, 0) };
    INT haloCount = 1;
    halo.SetSurroundColors(haloEdge, &haloCount);
    g.FillPath(&halo, &haloPath);
    SolidBrush sun(rgba(255, 235, 199, 214));
    g.FillEllipse(&sun, x + 302.0f, y + 250.0f, 36.0f, 36.0f);

    // Thin veils of cloud.
    SolidBrush veil(rgba(240, 190, 160, 18));
    g.FillEllipse(&veil, x - 60.0f, y + 142.0f, 330.0f, 22.0f);
    g.FillEllipse(&veil, x + 190.0f, y + 174.0f, 250.0f, 18.0f);
    g.FillEllipse(&veil, x + 400.0f, y + 128.0f, 270.0f, 18.0f);
    g.FillEllipse(&veil, x + 350.0f, y + 212.0f, 180.0f, 12.0f);

    // Far skyline: roofs, a clock tower and an observatory dome.
    SolidBrush skyline(rgba(53, 42, 55, 176));
    g.FillRectangle(&skyline, x - 10.0f, y + 236.0f, 66.0f, 104.0f);
    PointF roofA[] = { PointF(x - 16.0f, y + 238.0f), PointF(x + 22.0f, y + 197.0f), PointF(x + 58.0f, y + 238.0f) };
    g.FillPolygon(&skyline, roofA, 3);
    g.FillRectangle(&skyline, x + 46.0f, y + 274.0f, 50.0f, 66.0f);
    g.FillRectangle(&skyline, x + 92.0f, y + 232.0f, 76.0f, 108.0f);
    g.FillRectangle(&skyline, x + 115.0f, y + 178.0f, 30.0f, 56.0f);
    PointF spire[] = { PointF(x + 109.0f, y + 181.0f), PointF(x + 130.0f, y + 136.0f), PointF(x + 151.0f, y + 181.0f) };
    g.FillPolygon(&skyline, spire, 3);
    g.FillEllipse(&skyline, x + 127.0f, y + 129.0f, 6.0f, 6.0f);
    g.FillRectangle(&skyline, x + 166.0f, y + 260.0f, 52.0f, 80.0f);
    PointF roofB[] = { PointF(x + 160.0f, y + 262.0f), PointF(x + 191.0f, y + 234.0f), PointF(x + 224.0f, y + 262.0f) };
    g.FillPolygon(&skyline, roofB, 3);
    g.FillRectangle(&skyline, x + 430.0f, y + 258.0f, 68.0f, 82.0f);
    g.FillEllipse(&skyline, x + 434.0f, y + 226.0f, 60.0f, 66.0f);
    g.FillRectangle(&skyline, x + 460.0f, y + 196.0f, 7.0f, 38.0f);
    g.FillRectangle(&skyline, x + 498.0f, y + 276.0f, 46.0f, 64.0f);
    g.FillRectangle(&skyline, x + 536.0f, y + 244.0f, 82.0f, 96.0f);
    PointF roofC[] = { PointF(x + 530.0f, y + 246.0f), PointF(x + 576.0f, y + 214.0f), PointF(x + 622.0f, y + 246.0f) };
    g.FillPolygon(&skyline, roofC, 3);

    // A scattering of lit windows gives the silhouette some scale.
    SolidBrush window(rgba(255, 208, 139, 74));
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++) {
            if (((row * 3 + col * 2) % 4) == 0) continue;
            g.FillRectangle(&window, x + 101.0f + col * 19.0f, y + 243.0f + row * 18.0f, 4.0f, 7.0f);
        }
    }
    for (int i = 0; i < 5; i++) {
        g.FillRectangle(&window, x + 178.0f + i * 9.0f, y + 274.0f + (i % 2) * 15.0f, 3.5f, 6.0f);
    }
    for (int i = 0; i < 6; i++) {
        g.FillRectangle(&window, x + 548.0f + (i % 3) * 18.0f, y + 264.0f + (i / 3) * 22.0f, 4.0f, 7.0f);
    }

    // Street plane with light spilling toward the viewer.
    LinearGradientBrush street(PointF(x, y + 330.0f), PointF(x, y + card.Height),
                               rgba(112, 79, 65), rgba(25, 21, 26));
    g.FillRectangle(&street, RectF(x, y + 330.0f, card.Width, card.Height - 330.0f));
    SolidBrush spill(rgba(255, 204, 144, 18));
    g.FillEllipse(&spill, x + 240.0f, y + 342.0f, 390.0f, 150.0f);
    Pen seam(rgba(255, 219, 172, 16), 1.0f);
    const REAL vanishX = x + 300.0f, vanishY = y + 331.0f;
    for (int i = 0; i < 8; i++) {
        REAL bx = x - 210.0f + i * 142.0f;
        g.DrawLine(&seam, PointF(vanishX, vanishY), PointF(bx, y + card.Height));
    }
    g.DrawLine(&seam, PointF(x, y + 384.0f), PointF(x + card.Width, y + 384.0f));
    g.DrawLine(&seam, PointF(x, y + 424.0f), PointF(x + card.Width, y + 424.0f));

    // A single iron street lamp, warm against the dusk.
    GraphicsPath lampPath;
    lampPath.AddEllipse(x + 312.0f, y + 176.0f, 140.0f, 140.0f);
    PathGradientBrush lampGlow(&lampPath);
    lampGlow.SetCenterColor(rgba(255, 213, 143, 92));
    Color lampEdge[] = { rgba(255, 213, 143, 0) };
    INT lampCount = 1;
    lampGlow.SetSurroundColors(lampEdge, &lampCount);
    g.FillPath(&lampGlow, &lampPath);
    Pen iron(rgba(25, 20, 27, 215), 3.0f);
    g.DrawLine(&iron, PointF(x + 382.0f, y + 332.0f), PointF(x + 382.0f, y + 244.0f));
    g.DrawLine(&iron, PointF(x + 366.0f, y + 334.0f), PointF(x + 382.0f, y + 318.0f));
    g.DrawLine(&iron, PointF(x + 398.0f, y + 334.0f), PointF(x + 382.0f, y + 318.0f));
    SolidBrush ironFill(rgba(25, 20, 27, 230));
    g.FillEllipse(&ironFill, x + 372.0f, y + 226.0f, 20.0f, 22.0f);
    g.FillRectangle(&ironFill, x + 371.0f, y + 242.0f, 22.0f, 3.0f);
    SolidBrush flame(rgba(255, 231, 168, 205));
    g.FillEllipse(&flame, x + 378.0f, y + 231.0f, 8.0f, 11.0f);

    // Vignette and a soft sheen keep the eye inside the frame.
    LinearGradientBrush lowerFade(PointF(x, y + 300.0f), PointF(x, y + card.Height),
                                  rgba(8, 8, 12, 0), rgba(8, 8, 12, 108));
    g.FillRectangle(&lowerFade, RectF(x, y + 300.0f, card.Width, card.Height - 300.0f));
    LinearGradientBrush upperFade(PointF(x, y), PointF(x, y + 86.0f),
                                  rgba(6, 10, 16, 76), rgba(6, 10, 16, 0));
    g.FillRectangle(&upperFade, RectF(x, y, card.Width, 86.0f));

    // Small subtitle-preview badge.
    RectF badge(x + 20.0f, y + 18.0f, 104.0f, 30.0f);
    GraphicsPath badgePath;
    addRoundRect(badgePath, badge, 15.0f);
    SolidBrush badgeFill(rgba(15, 14, 17, 136));
    g.FillPath(&badgeFill, &badgePath);
    Pen badgeLine(rgba(255, 236, 198, 36), 1.0f);
    g.DrawPath(&badgeLine, &badgePath);
    SolidBrush liveDot(rgba(233, 198, 133));
    g.FillEllipse(&liveDot, x + 35.0f, y + 30.0f, 6.0f, 6.0f);
    uiText(g, L"字幕预览", 12.8f, FontStyleRegular, rgba(246, 235, 215, 236),
           x + 47.0f, y + 18.0f, 72.0f, 30.0f);

    // Subtitle rendered by the exact same renderer as the in-game overlay.
    std::wstring sample = previewSample(ui.s);
    int base = 28;
    int px = (base * ui.s.fontScale + 50) / 100;
    if (px < 12) px = 12;
    int maxW = (int)(card.Width * 0.92f);
    Box* box = renderBox(sample, px, maxW, ui.s.outline, ui.s.backing);
    REAL anchorX = card.X + card.Width * ui.s.posX / 100.0f;
    REAL bx = anchorX - box->w * 0.5f;
    if (bx < card.X) bx = card.X;
    if (bx > card.X + card.Width - box->w) bx = card.X + card.Width - box->w;
    REAL margin = card.Height * ui.s.bottomTenths / 1000.0f;
    REAL by = card.Y + card.Height - margin - box->h;
    if (by < card.Y) by = card.Y;
    if (by > card.Y + card.Height - box->h) by = card.Y + card.Height - box->h;
    g.DrawImage(box->bmp, (INT)llround(bx), (INT)llround(by), box->w, box->h);
    delete box;

    g.Restore(saved);
    Pen outline(rgba(255, 246, 228, 150), 1.0f);
    g.DrawPath(&outline, &clip);
}

static void drawPreview(Graphics& g, const UiState& ui)
{
    Bitmap* frame = uiGameFrame();
    if (!frame || frame->GetLastStatus() != Ok) {
        drawAbstractPreviewFallback(g, ui);
        return;
    }
    const RectF& card = kPreviewCard;
    GraphicsPath clip;
    addRoundRect(clip, card, 24.0f);
    GraphicsState saved = g.Save();
    g.SetClip(&clip);

    // A real in-game frame, unfiltered and uncropped: the rounded card is
    // exactly 16:9, like the monitor the subtitle is placed on.
    g.DrawImage(frame, card);

    // Very light cinematic shading at the edges keeps the badge and the
    // rounded outline legible without washing out the game's real contrast.
    LinearGradientBrush upperFade(PointF(card.X, card.Y), PointF(card.X, card.Y + 72.0f),
                                  rgba(6, 9, 14, 62), rgba(6, 9, 14, 0));
    g.FillRectangle(&upperFade, RectF(card.X, card.Y, card.Width, 72.0f));
    LinearGradientBrush lowerFade(PointF(card.X, card.Y + card.Height - 116.0f), PointF(card.X, card.Y + card.Height),
                                  rgba(6, 8, 12, 0), rgba(6, 8, 12, 138));
    g.FillRectangle(&lowerFade, RectF(card.X, card.Y + card.Height - 116.0f, card.Width, 116.0f));

    // Small caption, kept clear of the HUD in the upper left.
    RectF badge(card.X + card.Width - 120.0f, card.Y + 16.0f, 104.0f, 30.0f);
    GraphicsPath badgePath;
    addRoundRect(badgePath, badge, 15.0f);
    SolidBrush badgeFill(rgba(14, 13, 16, 192));
    g.FillPath(&badgeFill, &badgePath);
    Pen badgeLine(rgba(255, 236, 198, 44), 1.0f);
    g.DrawPath(&badgeLine, &badgePath);
    SolidBrush liveDot(rgba(233, 198, 133));
    g.FillEllipse(&liveDot, badge.X + 14.0f, badge.Y + 12.0f, 6.0f, 6.0f);
    uiText(g, L"字幕预览", 12.8f, FontStyleRegular, rgba(246, 235, 215, 236),
           badge.X + 27.0f, badge.Y, 72.0f, 30.0f);

    // Subtitle rendered by the exact same renderer as the in-game overlay.
    // Scale and percentages are derived from the monitor maths in
    // computeLayout()/overlayOrigin(): 378px preview height stands in for a
    // 1080p frame, so 100% type is 11px here (31px at 1080p).
    std::wstring sample = previewSample(ui.s);
    int base = 11;
    int px = (base * ui.s.fontScale + 50) / 100;
    if (px < 8) px = 8;
    int maxW = (int)(card.Width * 0.76f);
    Box* box = renderBox(sample, px, maxW, ui.s.outline, ui.s.backing);
    REAL anchorX = card.X + card.Width * ui.s.posX / 100.0f;
    REAL bx = anchorX - box->w * 0.5f;
    if (bx < card.X) bx = card.X;
    if (bx > card.X + card.Width - box->w) bx = card.X + card.Width - box->w;
    REAL margin = card.Height * ui.s.bottomTenths / 1000.0f;
    REAL by = card.Y + card.Height - margin - box->h;
    if (by < card.Y) by = card.Y;
    if (by > card.Y + card.Height - box->h) by = card.Y + card.Height - box->h;
    g.DrawImage(box->bmp, (INT)llround(bx), (INT)llround(by), box->w, box->h);
    delete box;

    g.Restore(saved);
    Pen outline(rgba(236, 211, 165, 48), 1.0f);
    g.DrawPath(&outline, &clip);
}

static void drawSettings(Graphics& g, const UiState& ui)
{
    // Clear, unblurred character artwork fills the whole window in its
    // original pastel palette. The interface uses dark espresso ink and light
    // frosted glass instead of dark scrims, so the artwork stays visible
    // everywhere.
    Bitmap* backdrop = uiBackdrop();
    if (backdrop && backdrop->GetLastStatus() == Ok) {
        g.DrawImage(backdrop, RectF(0.0f, 0.0f, (REAL)kUIW, (REAL)kUIH));
        // A whisper of warm cream over the art keeps fine type calm without
        // hiding the illustration's colour and shapes.
        SolidBrush veil(rgba(255, 247, 240, 26));
        g.FillRectangle(&veil, RectF(0.0f, 0.0f, (REAL)kUIW, (REAL)kUIH));
    } else {
        // Warm porcelain fallback for builds without embedded artwork.
        LinearGradientBrush base(PointF(0.0f, 0.0f), PointF((REAL)kUIW, (REAL)kUIH),
                                 rgba(246, 235, 222), rgba(224, 208, 190));
        g.FillRectangle(&base, 0.0f, 0.0f, (REAL)kUIW, (REAL)kUIH);
        GraphicsPath aura;
        aura.AddEllipse(-220.0f, -230.0f, 900.0f, 520.0f);
        PathGradientBrush ambient(&aura);
        ambient.SetCenterColor(rgba(226, 164, 110, 36));
        Color auraEdge[] = { rgba(226, 164, 110, 0) };
        INT auraCount = 1;
        ambient.SetSurroundColors(auraEdge, &auraCount);
        g.FillPath(&ambient, &aura);
    }

    // Header: small spaced wordmark, editorial title, quiet version capsule.
    PointF diamond[] = { PointF(50.0f, 25.0f), PointF(56.0f, 31.0f), PointF(50.0f, 37.0f), PointF(44.0f, 31.0f) };
    SolidBrush brassMark(rgba(112, 73, 36));
    g.FillPolygon(&brassMark, diamond, 4);
    uiText(g, L"SILVERVOICE   ·   SUBTITLE DISPLAY", 11.0f, FontStyleBold, rgba(103, 68, 36, 240),
           65.0f, 21.0f, 420.0f, 20.0f);
    uiText(g, L"字幕设置", 36.0f, FontStyleBold, rgba(42, 29, 23), 46.0f, 47.0f, 520.0f, 48.0f, StringAlignmentNear, uiSerifFamily());
    uiText(g, L"日 / 中 / 英 / 韩语音的中文字幕   ·   可读性与显示位置", 14.5f, FontStyleRegular, rgba(47, 33, 26, 248),
           49.0f, 97.0f, 680.0f, 22.0f);

    RectF capsule((REAL)kUIW - 166.0f, 36.0f, 82.0f, 28.0f);
    GraphicsPath capsulePath;
    addRoundRect(capsulePath, capsule, 14.0f);
    SolidBrush capsuleFill(rgba(255, 251, 244, 112));
    g.FillPath(&capsuleFill, &capsulePath);
    Pen capsuleLine(rgba(116, 77, 42, 118), 1.0f);
    g.DrawPath(&capsuleLine, &capsulePath);
    uiText(g, kUiVersion, 13.0f, FontStyleBold, rgba(101, 65, 32, 250), capsule.X, capsule.Y, capsule.Width, capsule.Height, StringAlignmentCenter);

    if (ui.hoverWinClose) {
        SolidBrush closeHover(rgba(255, 252, 246, 128));
        g.FillEllipse(&closeHover, kWinCloseCX - 18.0f, kWinCloseCY - 18.0f, 36.0f, 36.0f);
    }
    Pen closePen(rgba(52, 36, 28, ui.hoverWinClose ? 250 : 198), 1.55f);
    g.DrawLine(&closePen, kWinCloseCX - 4.5f, kWinCloseCY - 4.5f, kWinCloseCX + 4.5f, kWinCloseCY + 4.5f);
    g.DrawLine(&closePen, kWinCloseCX + 4.5f, kWinCloseCY - 4.5f, kWinCloseCX - 4.5f, kWinCloseCY + 4.5f);
    Pen headerRule(rgba(89, 62, 45, 58), 1.0f);
    g.DrawLine(&headerRule, 48.0f, 121.0f, (REAL)kUIW - 36.0f, 121.0f);

    // Per-voice-pack subtitle switches, visible at a glance in the top row.
    uiText(g, L"语音字幕", 12.4f, FontStyleBold, rgba(94, 59, 31, 232),
           702.0f, (REAL)kLangChipY, 70.0f, (REAL)kLangChipH);
    for (int i = 0; i < 4; i++) {
        drawLangChip(g, i, langEnabled(ui.s, i), ui.hoverLang == i || ui.pressedLang == i,
                     ui.pressedLang == i);
    }
    // Second row: one subtitle display language, independent of the voice
    // filters. Brass fill marks the current single choice.
    uiText(g, L"字幕语言", 12.4f, FontStyleBold, rgba(94, 59, 31, 232),
           702.0f, (REAL)kDisplayChipY, 70.0f, (REAL)kDisplayChipH);
    int chosenDisplay = displayLangIndex(ui.s);
    for (int i = 0; i < 4; i++) {
        drawDisplayChip(g, i, i == chosenDisplay,
                        ui.hoverDisplay == i || ui.pressedDisplay == i,
                        ui.pressedDisplay == i);
    }

    drawPreview(g, ui);

    // Control panel: two breathing groups, no stacked boxes per row.
    GraphicsPath panel;
    addRoundRect(panel, kControlPanel, 24.0f);
    LinearGradientBrush panelFill(PointF(kControlPanel.X, kControlPanel.Y),
                                  PointF(kControlPanel.X, kControlPanel.Y + kControlPanel.Height),
                                  rgba(255, 250, 244, 190), rgba(255, 244, 235, 174));
    g.FillPath(&panelFill, &panel);
    Pen panelRim(rgba(255, 255, 255, 168), 1.2f);
    g.DrawPath(&panelRim, &panel);

    auto section = [&](REAL top, const wchar_t* title) {
        SolidBrush tick(rgba(134, 86, 39, 244));
        g.FillRectangle(&tick, kTrackX0, top + 6.0f, 2.5f, 12.0f);
        uiText(g, title, 13.2f, FontStyleBold, rgba(99, 60, 25, 250), kTrackX0 + 13.0f, top - 2.0f, 160.0f, 24.0f);
        Pen rule(rgba(94, 66, 48, 42), 1.0f);
        g.DrawLine(&rule, kTrackX0 + 104.0f, top + 11.0f, kTrackX1, top + 11.0f);
    };
    section(148.0f, L"文字样式");
    Pen divider(rgba(94, 66, 48, 42), 1.0f);
    g.DrawLine(&divider, kTrackX0, 352.0f, kTrackX1, 352.0f);
    section(368.0f, L"显示位置");

    for (int i = 0; i < kSliderCount; i++) drawSlider(g, ui, i);

    ULONGLONG now = GetTickCount64();
    bool restoredNow = ui.feedback == 1 && now < ui.feedbackUntil;
    bool savedNow = ui.feedback == 2 && now < ui.feedbackUntil;
    drawButton(g, kBtnAtlasX, kBtnY, kBtnAtlasW, kBtnH, L"语音图鉴", 3,
               ui.hoverButton == 3, ui.pressedButton == 3);
    drawButton(g, kBtnCloseX, kBtnY, kBtnCloseW, kBtnH, L"关闭", 0,
               ui.hoverButton == 0, ui.pressedButton == 0);
    drawButton(g, kBtnResetX, kBtnY, kBtnResetW, kBtnH, L"恢复默认", 0,
               ui.hoverButton == 1, ui.pressedButton == 1, restoredNow);
    drawButton(g, kBtnSaveX, kBtnY, kBtnSaveW, kBtnH, L"保存并应用", 1,
               ui.hoverButton == 2, ui.pressedButton == 2, savedNow);

    // Status is a single quiet lamp plus one line of copy.
    const REAL dotY = kBtnY + kBtnH * 0.5f;
    if (savedNow) {
        SolidBrush dot(rgba(43, 113, 81));
        g.FillEllipse(&dot, 50.0f, dotY - 8.0f, 16.0f, 16.0f);
        Pen tick(rgba(255, 252, 240), 2.0f);
        tick.SetStartCap(LineCapRound);
        tick.SetEndCap(LineCapRound);
        g.DrawLine(&tick, 54.0f, dotY + 0.5f, 57.0f, dotY + 3.5f);
        g.DrawLine(&tick, 57.0f, dotY + 3.5f, 62.5f, dotY - 3.0f);
        uiText(g, L"已保存并应用   ·   游戏内字幕会实时更新", 14.2f, FontStyleBold, rgba(31, 87, 62, 252),
               68.0f, kBtnY, 560.0f, (REAL)kBtnH);
    } else if (restoredNow) {
        SolidBrush dot(rgba(196, 128, 47));
        g.FillEllipse(&dot, 50.0f, dotY - 4.0f, 8.0f, 8.0f);
        uiText(g, L"已恢复默认设置   ·   点「保存并应用」让它生效", 14.2f, FontStyleBold, rgba(112, 67, 26, 252),
               68.0f, kBtnY, 560.0f, (REAL)kBtnH);
    } else if (ui.dirty) {
        SolidBrush dot(rgba(171, 106, 42));
        g.FillEllipse(&dot, 50.0f, dotY - 3.5f, 7.0f, 7.0f);
        uiText(g, L"有未保存的更改   ·   保存后游戏内字幕立即生效", 14.2f, FontStyleRegular, rgba(98, 57, 21, 252),
               68.0f, kBtnY, 540.0f, (REAL)kBtnH);
    } else {
        SolidBrush dot(rgba(63, 122, 92));
        g.FillEllipse(&dot, 50.0f, dotY - 3.5f, 7.0f, 7.0f);
        uiText(g, L"已保存   ·   游戏内字幕会实时更新", 14.2f, FontStyleRegular, rgba(39, 54, 45, 250),
               68.0f, kBtnY, 540.0f, (REAL)kBtnH);
    }
    if (ui.confirmClose) drawModal(g, ui);
}

// ---------------------------------------------------------------------------
// Voice Atlas drawing
// ---------------------------------------------------------------------------

static RectF atlasCardRect(int idx)
{
    int official = 0, protagonist = 0;
    for (int i = 0; i < (int)g_atlas.size(); i++) {
        bool isPro = g_atlas[i].protagonist;
        int pos = isPro ? protagonist++ : official++;
        if (i == idx) {
            if (isPro) {
                return RectF((REAL)(kAtlasGridX + pos * (kAtlasCardW + kAtlasCardGapX)),
                             (REAL)kAtlasSpecialY, (REAL)kAtlasCardW, (REAL)kAtlasCardH);
            }
            int col = pos % kAtlasGridCols, row = pos / kAtlasGridCols;
            return RectF((REAL)(kAtlasGridX + col * (kAtlasCardW + kAtlasCardGapX)),
                         (REAL)(kAtlasGridY + row * (kAtlasCardH + kAtlasCardGapY)),
                         (REAL)kAtlasCardW, (REAL)kAtlasCardH);
        }
    }
    return RectF(-1000.0f, -1000.0f, 1.0f, 1.0f);
}

static void atlasPane(Graphics& g, const RectF& rect, REAL alphaTop, REAL alphaBottom)
{
    GraphicsPath shadowPath;
    addRoundRect(shadowPath, RectF(rect.X, rect.Y + 8.0f, rect.Width, rect.Height), 24.0f);
    SolidBrush shadow(rgba(56, 34, 22, 34));
    g.FillPath(&shadow, &shadowPath);
    GraphicsPath p;
    addRoundRect(p, rect, 24.0f);
    LinearGradientBrush fill(PointF(rect.X, rect.Y), PointF(rect.X, rect.Y + rect.Height),
                             rgba(255, 251, 245, alphaTop), rgba(255, 245, 236, alphaBottom));
    g.FillPath(&fill, &p);
    Pen rim(rgba(255, 255, 255, 186), 1.2f);
    g.DrawPath(&rim, &p);
}

static void drawAtlasHeader(Graphics& g, const UiState& ui)
{
    Bitmap* backdrop = uiBackdrop();
    if (backdrop && backdrop->GetLastStatus() == Ok) {
        g.DrawImage(backdrop, RectF(0.0f, 0.0f, (REAL)kUIW, (REAL)kUIH));
        SolidBrush veil(rgba(255, 248, 242, 42));
        g.FillRectangle(&veil, RectF(0.0f, 0.0f, (REAL)kUIW, (REAL)kUIH));
    } else {
        LinearGradientBrush base(PointF(0.0f, 0.0f), PointF((REAL)kUIW, (REAL)kUIH),
                                 rgba(246, 235, 222), rgba(224, 208, 190));
        g.FillRectangle(&base, 0.0f, 0.0f, (REAL)kUIW, (REAL)kUIH);
    }
    PointF diamond[] = { PointF(50.0f, 25.0f), PointF(56.0f, 31.0f), PointF(50.0f, 37.0f), PointF(44.0f, 31.0f) };
    SolidBrush brassMark(rgba(112, 73, 36));
    g.FillPolygon(&brassMark, diamond, 4);
    uiText(g, L"SILVERVOICE   ·   VOICE ATLAS", 11.0f, FontStyleBold, rgba(103, 68, 36, 240),
           65.0f, 21.0f, 420.0f, 20.0f);
    uiText(g, L"语音图鉴", 36.0f, FontStyleBold, rgba(42, 29, 23), 46.0f, 47.0f, 520.0f, 48.0f,
           StringAlignmentNear, uiSerifFamily());
    int total = 0, unique = 0, official = 0, pro = 0;
    for (size_t i = 0; i < g_atlas.size(); i++) {
        total += g_atlas[i].recordings;
        unique += g_atlas[i].totalLines();
        if (g_atlas[i].protagonist) pro++; else official++;
    }
    wchar_t sub[256];
    _snwprintf(sub, 255, L"收录 %d 位同行者与 %d 组主角声线  ·  %d 条语音 · %d 句独立台词  ·  点击角色查看分类",
               official, pro, total, unique);
    uiText(g, sub, 14.0f, FontStyleRegular, rgba(42, 29, 23, 252), 49.0f, 97.0f, 900.0f, 22.0f);

    // Same window chrome as settings; the atlas simply offers its own way back.
    if (ui.hoverWinClose) {
        SolidBrush closeHover(rgba(255, 252, 246, 128));
        g.FillEllipse(&closeHover, kWinCloseCX - 18.0f, kWinCloseCY - 18.0f, 36.0f, 36.0f);
    }
    Pen closePen(rgba(52, 36, 28, ui.hoverWinClose ? 250 : 198), 1.55f);
    g.DrawLine(&closePen, kWinCloseCX - 4.5f, kWinCloseCY - 4.5f, kWinCloseCX + 4.5f, kWinCloseCY + 4.5f);
    g.DrawLine(&closePen, kWinCloseCX + 4.5f, kWinCloseCY - 4.5f, kWinCloseCX - 4.5f, kWinCloseCY + 4.5f);
    Pen headerRule(rgba(89, 62, 45, 58), 1.0f);
    g.DrawLine(&headerRule, 48.0f, 121.0f, (REAL)kUIW - 36.0f, 121.0f);

    drawButton(g, kAtlasBackX, kAtlasBackY, kAtlasBackW, kAtlasBackH,
               ui.atlasChar >= 0 ? L"←  返回角色" : L"←  返回设置", 0,
               ui.atlasHoverBack, ui.atlasPressedBack);
}

static void drawAtlasList(Graphics& g, const UiState& ui)
{
    // Section heading: a brass tick, quiet tracked title, rule and count.
    auto heading = [&](REAL y, const wchar_t* title, const wchar_t* note, REAL noteW) {
        SolidBrush tick(rgba(134, 86, 39, 244));
        g.FillRectangle(&tick, (REAL)kAtlasGridX, y + 5.0f, 2.5f, 12.0f);
        uiText(g, title, 13.2f, FontStyleBold, rgba(99, 60, 25, 250), kAtlasGridX + 13.0f, y - 3.0f, 200.0f, 24.0f);
        Pen rule(rgba(93, 64, 45, 46), 1.0f);
        g.DrawLine(&rule, kAtlasGridX + 112.0f, y + 10.0f, (REAL)kUIW - 36.0f - noteW, y + 10.0f);
        if (note && *note) {
            uiText(g, note, 12.2f, FontStyleBold, rgba(83, 54, 34, 244),
                   (REAL)kUIW - 48.0f - noteW, y - 3.0f, noteW, 24.0f, StringAlignmentFar);
        }
    };
    heading(134.0f, L"同行者", L"19 位可收录角色  ·  按角色编号排列", 300.0f);
    heading(474.0f, L"主角侦探", L"同一人的两组声线  ·  不计入同行者", 300.0f);

    for (int i = 0; i < (int)g_atlas.size(); i++) {
        const AtlasChar& ch = g_atlas[i];
        RectF r = atlasCardRect(i);
        bool hover = ui.atlasHoverCard == i;
        bool pressed = ui.atlasPressedCard == i;
        REAL sink = pressed ? 1.0f : 0.0f;
        GraphicsPath shadowPath;
        addRoundRect(shadowPath, RectF(r.X, r.Y + 3.0f, r.Width, r.Height), 17.0f);
        SolidBrush shadow(rgba(71, 46, 30, hover ? 50 : 32));
        g.FillPath(&shadow, &shadowPath);
        GraphicsPath path;
        addRoundRect(path, RectF(r.X, r.Y + sink, r.Width, r.Height), 17.0f);
        LinearGradientBrush fill(PointF(r.X, r.Y), PointF(r.X, r.Y + r.Height),
                                 pressed ? rgba(247, 233, 210, 234) : (hover ? rgba(255, 253, 248, 246) : rgba(255, 250, 244, 224)),
                                 pressed ? rgba(238, 217, 186, 234) : (hover ? rgba(252, 241, 222, 244) : rgba(252, 240, 223, 218)));
        g.FillPath(&fill, &path);
        Pen rim(hover ? rgba(153, 100, 50, 198) : rgba(255, 255, 255, 190), hover ? 1.35f : 1.1f);
        g.DrawPath(&rim, &path);

        // Brass monogram seal. It is typographic, not a stand-in for official
        // character portraits, so no external artwork is required.
        const REAL mx = r.X + 31.0f, my = r.Y + sink + 29.0f;
        SolidBrush sealShadow(rgba(91, 56, 29, 34));
        g.FillEllipse(&sealShadow, mx - 18.0f, my - 17.0f, 38.0f, 38.0f);
        LinearGradientBrush sealFill(PointF(mx, my - 18.0f), PointF(mx, my + 18.0f),
                                     ch.protagonist ? rgba(253, 232, 220, 238) : rgba(251, 233, 199, 236),
                                     ch.protagonist ? rgba(235, 197, 174, 232) : rgba(226, 194, 145, 232));
        g.FillEllipse(&sealFill, mx - 18.0f, my - 18.0f, 36.0f, 36.0f);
        Pen sealRim(rgba(151, 100, 52, 158), 1.25f);
        g.DrawEllipse(&sealRim, mx - 18.0f, my - 18.0f, 36.0f, 36.0f);
        std::wstring glyph;
        if (ch.protagonist) glyph = (ch.name.find(L"女") != std::wstring::npos) ? L"女" : L"男";
        else glyph = ch.name.substr(0, 1);
        uiText(g, glyph, 19.0f, FontStyleBold, rgba(86, 52, 26, 246), mx - 18.0f, my - 18.0f, 36.0f, 36.0f,
               StringAlignmentCenter, uiSerifFamily());

        uiText(g, ch.name, 17.4f, FontStyleBold, rgba(42, 30, 24, 248), r.X + 62.0f, r.Y + sink + 7.0f,
               140.0f, 24.0f);
        std::wstring sub = ch.protagonist ? L"主角声线" : (ch.role.empty() ? L"同行者" : ch.role);
        uiText(g, sub, 11.8f, FontStyleRegular, rgba(82, 57, 42, 242), r.X + 62.0f, r.Y + sink + 31.0f,
               120.0f, 18.0f);
        wchar_t countText[32];
        _snwprintf(countText, 31, L"%d 句", ch.totalLines());
        uiText(g, countText, 12.0f, FontStyleBold, rgba(116, 70, 29, hover ? 255 : 244),
               r.X + r.Width - 76.0f, r.Y + sink + 8.0f, 62.0f, 20.0f, StringAlignmentFar);
        // Tiny chevron, brighter on hover: a non-colour cue that the card opens.
        Pen arrow(hover ? rgba(129, 79, 35, 230) : rgba(126, 86, 51, 128), 1.55f);
        const REAL ax = r.X + r.Width - 22.0f, ay = r.Y + sink + 37.0f;
        g.DrawLine(&arrow, ax - 4.0f, ay - 4.0f, ax, ay);
        g.DrawLine(&arrow, ax, ay, ax - 4.0f, ay + 4.0f);
    }
}

static void drawAtlasNotice(Graphics& g, const UiState& ui)
{
    const RectF r(kAtlasNoticeX, kAtlasNoticeY, kAtlasNoticeW, kAtlasNoticeH);
    GraphicsPath shadowPath;
    addRoundRect(shadowPath, RectF(r.X, r.Y + 3.0f, r.Width, r.Height), 16.0f);
    SolidBrush shadow(rgba(70, 45, 28, 28));
    g.FillPath(&shadow, &shadowPath);

    GraphicsPath p;
    addRoundRect(p, r, 16.0f);
    LinearGradientBrush fill(PointF(r.X, r.Y), PointF(r.X, r.Y + r.Height),
                             rgba(255, 250, 241, 224), rgba(252, 239, 220, 218));
    g.FillPath(&fill, &p);
    Pen rim(rgba(153, 102, 52, 104), 1.1f);
    g.DrawPath(&rim, &p);

    // A small brass information medallion introduces the help text without
    // competing with the character cards above.
    const REAL cx = r.X + 30.0f, cy = r.Y + r.Height * 0.5f;
    SolidBrush halo(rgba(244, 219, 171, 214));
    g.FillEllipse(&halo, cx - 15.0f, cy - 15.0f, 30.0f, 30.0f);
    Pen ring(rgba(151, 97, 44, 170), 1.3f);
    g.DrawEllipse(&ring, cx - 15.0f, cy - 15.0f, 30.0f, 30.0f);
    uiText(g, L"i", 17.0f, FontStyleBold, rgba(103, 61, 27, 248),
           cx - 15.0f, cy - 16.0f, 30.0f, 30.0f, StringAlignmentCenter, uiSerifFamily());

    uiText(g, L"官方文本与角色中配语音实际说出的字词略有出入，但意思相同，字幕为AI听译校订文本。",
           14.0f, FontStyleBold, rgba(67, 43, 28, 250), r.X + 58.0f, r.Y + 6.0f, 860.0f, 22.0f);
    uiText(g, L"点右侧按钮打开字幕文件，修改对应语音行并保存，重开游戏生效。",
           12.8f, FontStyleRegular, rgba(78, 53, 37, 244), r.X + 58.0f, r.Y + 29.0f, 860.0f, 22.0f);

    drawButton(g, kAtlasEditX, kAtlasEditY, kAtlasEditW, kAtlasEditH, L"修改字幕文件", 3,
               ui.atlasHoverEdit, ui.atlasPressedEdit);
}

static void wrapAtlasLine(Graphics& g, const std::wstring& text, Font& font, REAL maxW,
                          std::vector<std::wstring>& out)
{
    if (text.empty()) { out.push_back(L""); return; }
    StringFormat measureFmt(StringFormat::GenericTypographic());
    measureFmt.SetFormatFlags(measureFmt.GetFormatFlags() | StringFormatFlagsNoWrap |
                              StringFormatFlagsMeasureTrailingSpaces);
    std::wstring cur;
    for (size_t i = 0; i < text.size();) {
        size_t len = 1;
        if (i + 1 < text.size() && text[i] >= 0xD800 && text[i] <= 0xDBFF) len = 2;
        std::wstring candidate = cur + text.substr(i, len);
        RectF layout;
        g.MeasureString(candidate.c_str(), (INT)candidate.size(), &font, PointF(0.0f, 0.0f), &measureFmt, &layout);
        if (cur.empty() || layout.Width <= maxW) {
            cur = candidate;
            i += len;
        } else {
            // Never start a wrapped line with closing punctuation.
            const wchar_t* noStart = L"，。、；：！？）》」』】…—”’";
            if (len == 1 && wcschr(noStart, text[i]) && cur.size() > 1) {
                wchar_t carry = cur[cur.size() - 1];
                cur.erase(cur.size() - 1);
                out.push_back(cur);
                cur.clear();
                cur += carry;
                cur += text[i];
                i++;
            } else {
                out.push_back(cur);
                cur = text.substr(i, len);
                i += len;
            }
        }
    }
    if (!cur.empty()) out.push_back(cur);
}

static void drawAtlasDetail(Graphics& g, UiState& ui)
{
    if (ui.atlasChar < 0 || ui.atlasChar >= (int)g_atlas.size()) { ui.atlasChar = -1; return; }
    const AtlasChar& ch = g_atlas[ui.atlasChar];
    if (ui.atlasCat < 0 || ui.atlasCat >= (int)ch.cats.size()) { ui.atlasCat = 0; ui.atlasScroll = 0; }
    const AtlasCategory& cat = ch.cats[ui.atlasCat];

    const RectF leftPane(kAtlasLeftX, kAtlasTopY, kAtlasLeftW, kAtlasPaneH);
    const RectF rightPane(kAtlasRightX, kAtlasTopY, kAtlasRightW, kAtlasPaneH);
    atlasPane(g, leftPane, 232.0f, 214.0f);
    atlasPane(g, rightPane, 236.0f, 222.0f);

    wchar_t codeLine[96];
    _snwprintf(codeLine, 95, L"%s   ·   %s", ch.code.c_str(), ch.protagonist ? L"主角声线" : L"同行者");
    uiText(g, codeLine, 11.3f, FontStyleBold, rgba(112, 72, 36, 238), 70.0f, 148.0f, 220.0f, 18.0f);
    uiText(g, ch.name, 30.0f, FontStyleBold, rgba(42, 29, 23), 69.0f, 169.0f, 226.0f, 45.0f,
           StringAlignmentNear, uiSerifFamily());

    std::wstring roleLine = ch.protagonist ? L"主角声线" : (ch.role.empty() ? L"同行者" : ch.role);
    wchar_t stat[64];
    _snwprintf(stat, 63, L"  ·  %d 条语音 · %d 句台词", ch.recordings, ch.totalLines());
    roleLine += stat;
    uiText(g, roleLine, 12.8f, FontStyleRegular, rgba(103, 67, 38, 236), 70.0f, 220.0f, 230.0f, 20.0f);
    Pen divider(rgba(94, 66, 48, 46), 1.0f);
    g.DrawLine(&divider, 70.0f, 252.0f, 296.0f, 252.0f);
    uiText(g, L"语音分类", 13.2f, FontStyleBold, rgba(99, 60, 25, 250), 70.0f, 259.0f, 140.0f, 22.0f);
    wchar_t catCount[64];
    _snwprintf(catCount, 63, L"%d 类", (int)ch.cats.size());
    uiText(g, catCount, 12.2f, FontStyleRegular, rgba(95, 68, 50, 222), 220.0f, 259.0f, 76.0f, 22.0f,
           StringAlignmentFar);

    for (int i = 0; i < (int)ch.cats.size(); i++) {
        REAL y = (REAL)(kAtlasCatY + i * kAtlasCatPitch);
        bool sel = i == ui.atlasCat;
        bool hover = ui.atlasHoverCat == i;
        bool pressed = ui.atlasPressedCat == i;
        REAL sink = pressed ? 1.0f : 0.0f;
        RectF r((REAL)kAtlasCatX, y + sink, (REAL)kAtlasCatW, (REAL)kAtlasCatH);
        GraphicsPath p;
        addRoundRect(p, r, 11.0f);
        if (sel) {
            LinearGradientBrush fill(PointF(r.X, r.Y), PointF(r.X, r.Y + r.Height),
                                     pressed ? rgba(193, 134, 67, 244) : rgba(214, 164, 94, 244),
                                     pressed ? rgba(159, 102, 45, 242) : rgba(176, 121, 56, 242));
            g.FillPath(&fill, &p);
            Pen rim(rgba(255, 244, 218, hover ? 148 : 112), 1.0f);
            g.DrawPath(&rim, &p);
            // Small ivory notch confirms the selection without relying on fill.
            SolidBrush notch(rgba(255, 247, 230, 244));
            g.FillEllipse(&notch, r.X + 11.0f, r.Y + r.Height * 0.5f - 2.2f, 4.4f, 4.4f);
            uiText(g, ch.cats[i].label, 13.4f, FontStyleBold, rgba(255, 250, 238, 252),
                   r.X + 22.0f, r.Y, r.Width - 74.0f, r.Height);
            wchar_t n[24];
            _snwprintf(n, 23, L"%d", (int)ch.cats[i].lines.size());
            uiText(g, n, 12.2f, FontStyleBold, rgba(255, 247, 230, 236), r.X + r.Width - 50.0f, r.Y, 36.0f, r.Height,
                   StringAlignmentFar);
        } else {
            SolidBrush fill(hover ? rgba(255, 252, 245, 206) : rgba(255, 250, 243, 112));
            g.FillPath(&fill, &p);
            if (hover) {
                Pen rim(rgba(150, 101, 54, 120), 1.0f);
                g.DrawPath(&rim, &p);
            }
            uiText(g, ch.cats[i].label, 13.4f, FontStyleRegular, rgba(66, 45, 32, hover ? 255 : 238),
                   r.X + 14.0f, r.Y, r.Width - 66.0f, r.Height);
            wchar_t n[24];
            _snwprintf(n, 23, L"%d", (int)ch.cats[i].lines.size());
            uiText(g, n, 12.2f, FontStyleBold, rgba(119, 77, 42, hover ? 250 : 212), r.X + r.Width - 50.0f, r.Y, 36.0f, r.Height,
                   StringAlignmentFar);
        }
    }

    // Right pane: active category and wrapped, scrollable lines.
    uiText(g, cat.label, 21.0f, FontStyleBold, rgba(48, 34, 26, 248), kAtlasLinesLeft - 2.0f, 147.0f, 420.0f, 32.0f);
    Font lineFont(uiSansFamily(), 16.2f, FontStyleRegular, UnitPixel);
    struct WrappedRow { std::vector<std::wstring> segs; REAL height; };
    std::vector<WrappedRow> rows;
    REAL totalH = 0.0f;
    const REAL lineH = 28.0f, rowGap = 13.0f;
    const REAL availW = kAtlasLinesRight - (kAtlasLinesLeft + 36.0f);
    for (size_t i = 0; i < cat.lines.size(); i++) {
        WrappedRow row;
        wrapAtlasLine(g, cat.lines[i], lineFont, availW, row.segs);
        row.height = (REAL)row.segs.size() * lineH + rowGap;
        rows.push_back(row);
        totalH += row.height;
    }
    const REAL viewH = kAtlasLinesBottom - kAtlasLinesTop;
    const REAL contentH = std::max(totalH - rowGap + 4.0f, 0.0f);
    ui.atlasMaxScroll = (int)std::ceil(std::max(0.0f, contentH - viewH));
    if (ui.atlasMaxScroll < 0) ui.atlasMaxScroll = 0;
    if (ui.atlasScroll < 0) ui.atlasScroll = 0;
    if (ui.atlasScroll > ui.atlasMaxScroll) ui.atlasScroll = ui.atlasMaxScroll;

    wchar_t rightInfo[96];
    if (ui.atlasMaxScroll > 0)
        _snwprintf(rightInfo, 95, L"%d 句台词  ·  滚轮或方向键浏览", (int)cat.lines.size());
    else
        _snwprintf(rightInfo, 95, L"%d 句台词", (int)cat.lines.size());
    uiText(g, rightInfo, 12.6f, FontStyleRegular, rgba(99, 70, 48, 232),
           kAtlasLinesRight - 300.0f, 147.0f, 300.0f, 32.0f, StringAlignmentFar);
    Pen rule(rgba(94, 66, 48, 44), 1.0f);
    g.DrawLine(&rule, kAtlasLinesLeft - 2.0f, 192.0f, kAtlasLinesRight, 192.0f);

    GraphicsState saved = g.Save();
    g.SetClip(RectF(kAtlasLinesLeft - 4.0f, kAtlasLinesTop - 1.0f,
                    kAtlasLinesRight - kAtlasLinesLeft + 8.0f, viewH + 2.0f));
    REAL y = kAtlasLinesTop - (REAL)ui.atlasScroll;
    for (int i = 0; i < (int)rows.size(); i++) {
        const WrappedRow& row = rows[i];
        REAL bottom = y + row.height;
        if (bottom >= kAtlasLinesTop - 2.0f && y <= kAtlasLinesBottom + 2.0f) {
            wchar_t num[16];
            _snwprintf(num, 15, L"%02d", i + 1);
            uiText(g, num, 12.2f, FontStyleBold, rgba(150, 101, 52, 232),
                   kAtlasLinesLeft, y + 1.0f, 28.0f, lineH, StringAlignmentFar);
            for (size_t j = 0; j < row.segs.size(); j++) {
                uiText(g, row.segs[j], 16.2f, FontStyleRegular, rgba(45, 33, 27, 248),
                       kAtlasLinesLeft + 36.0f, y + (REAL)j * lineH, availW + 4.0f, lineH);
            }
            if (i + 1 < (int)rows.size()) {
                Pen sep(rgba(94, 66, 48, 30), 1.0f);
                g.DrawLine(&sep, kAtlasLinesLeft, bottom - 5.0f, kAtlasLinesRight, bottom - 5.0f);
            }
        }
        y = bottom;
    }
    g.Restore(saved);

    if (ui.atlasMaxScroll > 0) {
        const REAL barX = kAtlasRightX + kAtlasRightW - 21.0f;
        SolidBrush track(rgba(102, 73, 51, 36));
        g.FillRectangle(&track, barX, kAtlasLinesTop, 4.0f, viewH);
        REAL visFrac = std::min(1.0f, viewH / std::max(viewH, contentH));
        REAL thumbH = std::max(34.0f, viewH * visFrac);
        REAL travel = viewH - thumbH;
        REAL t = ui.atlasMaxScroll > 0 ? (REAL)ui.atlasScroll / (REAL)ui.atlasMaxScroll : 0.0f;
        SolidBrush thumb(rgba(155, 104, 55, 158));
        g.FillRectangle(&thumb, barX - 0.5f, kAtlasLinesTop + travel * t, 5.0f, thumbH);
    }
}

static void drawAtlas(Graphics& g, UiState& ui)
{
    drawAtlasHeader(g, ui);
    if (g_atlas.empty()) {
        GraphicsPath p;
        RectF r(340.0f, 242.0f, 520.0f, 150.0f);
        addRoundRect(p, r, 24.0f);
        SolidBrush fill(rgba(255, 251, 245, 242));
        g.FillPath(&fill, &p);
        uiText(g, L"还没有找到语音图鉴数据", 22.0f, FontStyleBold, rgba(48, 34, 26), r.X, r.Y + 34.0f, r.Width, 34.0f,
               StringAlignmentCenter, uiSerifFamily());
        uiText(g, L"请确认 voice_atlas.tsv 与 settings.exe 放在同一个文件夹。", 14.2f, FontStyleRegular,
               rgba(79, 53, 36, 238), r.X, r.Y + 82.0f, r.Width, 24.0f, StringAlignmentCenter);
    } else if (ui.atlasChar < 0) {
        ui.atlasMaxScroll = 0;
        drawAtlasList(g, ui);
    } else {
        drawAtlasDetail(g, ui);
    }
    drawAtlasNotice(g, ui);
    if (ui.confirmClose) drawModal(g, ui);
}

static bool saveUiSettings(HWND hwnd, UiState& ui)
{
    if (!saveSettings(config_path(), ui.s)) {
        MessageBoxW(hwnd, L"无法写入设置文件 settings.ini。\n请检查 mod 文件夹是否可写，或是否被杀毒软件拦截。",
                    L"SilverVoice 字幕设置", MB_OK | MB_ICONERROR);
        return false;
    }
    ui.saved = normalized(ui.s);
    ui.s = ui.saved;
    ui.dirty = false;
    return true;
}

static bool hitButton(const UiState& ui, REAL x, REAL y, int& which)
{
    (void)ui;
    (void)x;
    if (y < (REAL)kBtnY - 4.0f || y > (REAL)(kBtnY + kBtnH + 4)) return false;
    if (x >= kBtnAtlasX && x <= kBtnAtlasX + kBtnAtlasW) { which = 3; return true; }
    if (x >= kBtnCloseX && x <= kBtnCloseX + kBtnCloseW) { which = 0; return true; }
    if (x >= kBtnResetX && x <= kBtnResetX + kBtnResetW) { which = 1; return true; }
    if (x >= kBtnSaveX && x <= kBtnSaveX + kBtnSaveW) { which = 2; return true; }
    return false;
}

static bool hitModalButton(const UiState& ui, REAL x, REAL y, int& which)
{
    if (!ui.confirmClose) return false;
    if (y < (REAL)kModalBtnY - 4.0f || y > (REAL)(kModalBtnY + kModalBtnH + 4)) return false;
    if (x >= kModalCancelX && x <= kModalCancelX + kModalCancelW) { which = 0; return true; }
    if (x >= kModalMinX && x <= kModalMinX + kModalMinW) { which = 1; return true; }
    if (x >= kModalCloseX && x <= kModalCloseX + kModalCloseW) { which = 2; return true; }
    return false;
}

static int hitSlider(REAL x, REAL y)
{
    for (int i = 0; i < kSliderCount; i++) {
        REAL rowY = (REAL)kSliderTrackY[i];
        if (x >= kTrackX0 - 18.0f && x <= kTrackX1 + 18.0f && y >= rowY - 18.0f && y <= rowY + 18.0f) return i;
    }
    return -1;
}

static int hitLangChip(REAL x, REAL y)
{
    if (y < (REAL)kLangChipY - 3.0f || y > (REAL)(kLangChipY + kLangChipH + 3)) return -1;
    for (int i = 0; i < 4; i++) {
        REAL cx = (REAL)(kLangChipX + i * (kLangChipW + kLangChipGap));
        if (x >= cx && x <= cx + kLangChipW) return i;
    }
    return -1;
}

static int hitDisplayChip(REAL x, REAL y)
{
    if (y < (REAL)kDisplayChipY - 3.0f || y > (REAL)(kDisplayChipY + kDisplayChipH + 3)) return -1;
    for (int i = 0; i < 4; i++) {
        REAL cx = (REAL)(kDisplayChipX + i * (kDisplayChipW + kDisplayChipGap));
        if (x >= cx && x <= cx + kDisplayChipW) return i;
    }
    return -1;
}

static bool hitAtlasBack(REAL x, REAL y)
{
    return x >= (REAL)kAtlasBackX - 2.0f && x <= (REAL)(kAtlasBackX + kAtlasBackW) + 2.0f &&
           y >= (REAL)kAtlasBackY - 3.0f && y <= (REAL)(kAtlasBackY + kAtlasBackH) + 3.0f;
}

static bool hitAtlasEdit(REAL x, REAL y)
{
    return x >= (REAL)kAtlasEditX - 2.0f && x <= (REAL)(kAtlasEditX + kAtlasEditW) + 2.0f &&
           y >= (REAL)kAtlasEditY - 3.0f && y <= (REAL)(kAtlasEditY + kAtlasEditH) + 3.0f;
}

// Open the subtitle table that this mod actually loads, in Notepad, so a
// player can correct a mistaken line without digging through the mod folder.
static void openSubtitleEditor(HWND hwnd)
{
    std::wstring dir = module_dir();
    std::wstring path = dir + L"\\subs.tsv";
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        MessageBoxW(hwnd, L"找不到字幕文件 subs.tsv。\n请确认它与 settings.exe 位于同一个 Mod 文件夹。",
                    L"SilverVoice 字幕设置", MB_OK | MB_ICONERROR);
        return;
    }
    // CreateProcess with the explicit System32 path works even where the
    // notepad.exe App Execution Alias refuses ShellExecuteW with error 5.
    wchar_t winDir[MAX_PATH] = { 0 };
    UINT n = GetSystemDirectoryW(winDir, MAX_PATH);
    std::wstring exe = (n > 0 && n < MAX_PATH) ? std::wstring(winDir) + L"\\notepad.exe" : L"notepad.exe";
    std::wstring cmd = L"\"" + exe + L"\" \"" + path + L"\"";
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    BOOL ok = CreateProcessW(exe.c_str(), &cmd[0], NULL, NULL, FALSE, 0, NULL, dir.c_str(), &si, &pi);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        MessageBoxW(hwnd, L"无法打开记事本。\n你可以在 Mod 文件夹中用文本编辑器手动打开 subs.tsv。",
                    L"SilverVoice 字幕设置", MB_OK | MB_ICONERROR);
    }
}

static int hitAtlasCard(REAL x, REAL y)
{
    for (int i = 0; i < (int)g_atlas.size(); i++) {
        RectF r = atlasCardRect(i);
        if (x >= r.X && x <= r.X + r.Width && y >= r.Y && y <= r.Y + r.Height) return i;
    }
    return -1;
}

static int hitAtlasCat(const UiState& ui, REAL x, REAL y)
{
    if (ui.atlasChar < 0 || ui.atlasChar >= (int)g_atlas.size()) return -1;
    int count = (int)g_atlas[ui.atlasChar].cats.size();
    if (x < (REAL)kAtlasCatX - 3.0f || x > (REAL)(kAtlasCatX + kAtlasCatW) + 3.0f) return -1;
    for (int i = 0; i < count; i++) {
        REAL top = (REAL)(kAtlasCatY + i * kAtlasCatPitch);
        if (y >= top - 2.0f && y <= top + (REAL)kAtlasCatH + 2.0f) return i;
    }
    return -1;
}

static void clearAtlasHover(UiState& ui)
{
    ui.atlasHoverCard = -1;
    ui.atlasHoverCat = -1;
    ui.atlasHoverBack = false;
    ui.atlasHoverEdit = false;
}

static void clearAtlasPressed(UiState& ui)
{
    ui.atlasPressedCard = -1;
    ui.atlasPressedCat = -1;
    ui.atlasPressedBack = false;
    ui.atlasPressedEdit = false;
}

static void clampAtlasScroll(UiState& ui)
{
    if (ui.atlasScroll < 0) ui.atlasScroll = 0;
    if (ui.atlasScroll > ui.atlasMaxScroll) ui.atlasScroll = ui.atlasMaxScroll;
}

static bool hitWinClose(REAL x, REAL y)
{
    REAL dx = x - kWinCloseCX, dy = y - kWinCloseCY;
    return dx * dx + dy * dy <= 25.0f * 25.0f;
}

static POINT logicalMouse(HWND hwnd, LPARAM l)
{
    POINT p;
    p.x = (short)LOWORD(l);
    p.y = (short)HIWORD(l);
    (void)hwnd;
    p.x = (LONG)llround(p.x / g_ui->scale);
    p.y = (LONG)llround(p.y / g_ui->scale);
    return p;
}

static void dragSliderTo(UiState& ui, REAL x)
{
    int idx = ui.activeSlider;
    if (idx < 0) return;
    int lo, hi, step;
    sliderSpec(idx, lo, hi, step);
    REAL t = (x - kTrackX0) / (kTrackX1 - kTrackX0);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    int v = lo + (int)llround(t * (hi - lo) / step) * step;
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    if (sliderValue(ui.s, idx) != v) {
        setSliderValue(ui.s, idx, v);
        ui.dirty = !sameSettings(ui.s, ui.saved);
        ui.feedback = 0;
    }
}

static void beginFeedback(UiState& ui, HWND hwnd, int kind, DWORD ms)
{
    ui.feedback = kind;
    ui.feedbackUntil = GetTickCount64() + ms;
    SetTimer(hwnd, 1, 40, NULL);
    InvalidateRect(hwnd, NULL, FALSE);
}

static void openConfirmClose(UiState& ui, HWND hwnd)
{
    if (ui.confirmClose) return;
    ui.confirmClose = true;
    ui.hoverModal = -1;
    ui.pressedModal = -1;
    ui.pressedButton = -1;
    ui.pressedLang = -1;
    ui.pressedDisplay = -1;
    ui.activeSlider = -1;
    ui.hoverButton = -1;
    ui.hoverSlider = -1;
    ui.hoverLang = -1;
    ui.hoverDisplay = -1;
    ui.hoverWinClose = false;
    clearAtlasHover(ui);
    clearAtlasPressed(ui);
    InvalidateRect(hwnd, NULL, FALSE);
}

static void dismissConfirmClose(UiState& ui)
{
    ui.confirmClose = false;
    ui.hoverModal = -1;
    ui.pressedModal = -1;
    ui.hoverButton = -1;
    ui.hoverSlider = -1;
    ui.hoverLang = -1;
    ui.hoverDisplay = -1;
    ui.hoverWinClose = false;
    clearAtlasHover(ui);
}

static void updateHover(UiState& ui, HWND hwnd, REAL x, REAL y)
{
    if (ui.confirmClose) {
        int hm = -1;
        hitModalButton(ui, x, y, hm);
        if (hm != ui.hoverModal) {
            ui.hoverModal = hm;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return;
    }
    if (ui.atlasOpen) {
        bool hc = hitWinClose(x, y);
        bool hb = hitAtlasBack(x, y);
        bool he = hitAtlasEdit(x, y);
        int card = -1, cat = -1;
        if (ui.atlasChar < 0) card = hitAtlasCard(x, y);
        else cat = hitAtlasCat(ui, x, y);
        if (hb != ui.atlasHoverBack || he != ui.atlasHoverEdit || card != ui.atlasHoverCard ||
            cat != ui.atlasHoverCat || hc != ui.hoverWinClose) {
            ui.atlasHoverBack = hb;
            ui.atlasHoverEdit = he;
            ui.atlasHoverCard = card;
            ui.atlasHoverCat = cat;
            ui.hoverWinClose = hc;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return;
    }
    int hb = -1;
    hitButton(ui, x, y, hb);
    int hs = hitSlider(x, y);
    int hl = hitLangChip(x, y);
    int hd = hitDisplayChip(x, y);
    bool hc = hitWinClose(x, y);
    if (hb != ui.hoverButton || hs != ui.hoverSlider || hl != ui.hoverLang || hd != ui.hoverDisplay || hc != ui.hoverWinClose) {
        ui.hoverButton = hb;
        ui.hoverSlider = hs;
        ui.hoverLang = hl;
        ui.hoverDisplay = hd;
        ui.hoverWinClose = hc;
        InvalidateRect(hwnd, NULL, FALSE);
    }
}

static LRESULT CALLBACK settingsProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    UiState& ui = *g_ui;
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_TIMER:
            if (w == 1) {
                ULONGLONG now = GetTickCount64();
                if (ui.feedback == 0 || now >= ui.feedbackUntil) {
                    ui.feedback = 0;
                    KillTimer(hwnd, 1);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        case WM_NCHITTEST: {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(hwnd, &p);
            REAL x = (REAL)(p.x / ui.scale), y = (REAL)(p.y / ui.scale);
            if (!ui.confirmClose && y >= 0.0f && y <= 114.0f && !hitWinClose(x, y) &&
                (ui.atlasOpen ? !hitAtlasBack(x, y) : (hitLangChip(x, y) < 0 && hitDisplayChip(x, y) < 0))) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            int pw = (int)llround(kUIW * ui.scale);
            int ph = (int)llround(kUIH * ui.scale);
            Bitmap canvas(pw, ph, PixelFormat32bppPARGB);
            Graphics g(&canvas);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            g.ScaleTransform((REAL)ui.scale, (REAL)ui.scale);
            if (ui.atlasOpen) drawAtlas(g, ui);
            else drawSettings(g, ui);
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP hbm = NULL;
            if (canvas.GetHBITMAP(Color(255, 22, 24, 30), &hbm) == Ok && hbm) {
                HGDIOBJ old = SelectObject(mem, hbm);
                BitBlt(hdc, 0, 0, pw, ph, mem, 0, 0, SRCCOPY);
                SelectObject(mem, old);
                DeleteObject(hbm);
            }
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            POINT p = logicalMouse(hwnd, l);
            if (ui.confirmClose) {
                int mb = -1;
                if (hitModalButton(ui, (REAL)p.x, (REAL)p.y, mb)) {
                    ui.pressedModal = mb;
                    ui.hoverModal = mb;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
            if (hitWinClose((REAL)p.x, (REAL)p.y)) {
                openConfirmClose(ui, hwnd);
                return 0;
            }
            if (ui.atlasOpen) {
                if (hitAtlasEdit((REAL)p.x, (REAL)p.y)) {
                    ui.atlasPressedEdit = true;
                    ui.atlasHoverEdit = true;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
                if (hitAtlasBack((REAL)p.x, (REAL)p.y)) {
                    ui.atlasPressedBack = true;
                    ui.atlasHoverBack = true;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
                if (ui.atlasChar < 0) {
                    int card = hitAtlasCard((REAL)p.x, (REAL)p.y);
                    if (card >= 0) {
                        ui.atlasPressedCard = card;
                        ui.atlasHoverCard = card;
                        SetCapture(hwnd);
                        InvalidateRect(hwnd, NULL, FALSE);
                    }
                } else {
                    int cat = hitAtlasCat(ui, (REAL)p.x, (REAL)p.y);
                    if (cat >= 0) {
                        ui.atlasPressedCat = cat;
                        ui.atlasHoverCat = cat;
                        SetCapture(hwnd);
                        InvalidateRect(hwnd, NULL, FALSE);
                    }
                }
                return 0;
            }
            int chip = hitLangChip((REAL)p.x, (REAL)p.y);
            if (chip >= 0) {
                ui.pressedLang = chip;
                ui.hoverLang = chip;
                SetCapture(hwnd);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            int display = hitDisplayChip((REAL)p.x, (REAL)p.y);
            if (display >= 0) {
                ui.pressedDisplay = display;
                ui.hoverDisplay = display;
                SetCapture(hwnd);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            int btn = -1;
            if (hitButton(ui, (REAL)p.x, (REAL)p.y, btn)) {
                ui.pressedButton = btn;
                ui.hoverButton = btn;
                SetCapture(hwnd);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            int idx = hitSlider((REAL)p.x, (REAL)p.y);
            if (idx >= 0) {
                ui.activeSlider = idx;
                SetCapture(hwnd);
                dragSliderTo(ui, (REAL)p.x);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            POINT p = logicalMouse(hwnd, l);
            if (!ui.trackingMouse) {
                TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                ui.trackingMouse = true;
            }
            if (ui.confirmClose) {
                if (ui.pressedModal < 0) updateHover(ui, hwnd, (REAL)p.x, (REAL)p.y);
            } else if (ui.activeSlider >= 0) {
                dragSliderTo(ui, (REAL)p.x);
                InvalidateRect(hwnd, NULL, FALSE);
            } else {
                updateHover(ui, hwnd, (REAL)p.x, (REAL)p.y);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            ui.trackingMouse = false;
            if (ui.hoverButton != -1 || ui.hoverSlider != -1 || ui.hoverLang != -1 || ui.hoverDisplay != -1 || ui.hoverWinClose || ui.hoverModal != -1 ||
                ui.atlasHoverCard != -1 || ui.atlasHoverCat != -1 || ui.atlasHoverBack || ui.atlasHoverEdit) {
                ui.hoverButton = -1;
                ui.hoverSlider = -1;
                ui.hoverLang = -1;
                ui.hoverDisplay = -1;
                ui.hoverWinClose = false;
                ui.hoverModal = -1;
                clearAtlasHover(ui);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_LBUTTONUP: {
            POINT up = logicalMouse(hwnd, l);
            if (ui.atlasPressedBack || ui.atlasPressedCard >= 0 || ui.atlasPressedCat >= 0 || ui.atlasPressedEdit) {
                bool wasBack = ui.atlasPressedBack;
                bool wasEdit = ui.atlasPressedEdit;
                int card = ui.atlasPressedCard;
                int cat = ui.atlasPressedCat;
                clearAtlasPressed(ui);
                ReleaseCapture();
                if (wasEdit && hitAtlasEdit((REAL)up.x, (REAL)up.y)) {
                    openSubtitleEditor(hwnd);
                } else if (wasBack && hitAtlasBack((REAL)up.x, (REAL)up.y)) {
                    if (ui.atlasChar >= 0) {
                        ui.atlasChar = -1;
                        ui.atlasCat = 0;
                        ui.atlasScroll = 0;
                    } else {
                        ui.atlasOpen = false;
                        ui.atlasChar = -1;
                        ui.atlasScroll = 0;
                    }
                } else if (card >= 0 && hitAtlasCard((REAL)up.x, (REAL)up.y) == card) {
                    ui.atlasChar = card;
                    ui.atlasCat = 0;
                    ui.atlasScroll = 0;
                    ui.feedback = 0;
                } else if (cat >= 0 && hitAtlasCat(ui, (REAL)up.x, (REAL)up.y) == cat) {
                    ui.atlasCat = cat;
                    ui.atlasScroll = 0;
                    ui.feedback = 0;
                }
                updateHover(ui, hwnd, (REAL)up.x, (REAL)up.y);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (ui.pressedButton >= 0) {
                int pressed = ui.pressedButton;
                ui.pressedButton = -1;
                ReleaseCapture();
                int hit = -1;
                bool over = hitButton(ui, (REAL)up.x, (REAL)up.y, hit) && hit == pressed;
                if (over) {
                    if (pressed == 3) {
                        if (!ui.atlasOpen) {
                            ui.atlasOpen = true;
                            ui.atlasChar = -1;
                            ui.atlasCat = 0;
                            ui.atlasScroll = 0;
                            ui.atlasMaxScroll = 0;
                            clearAtlasHover(ui);
                            clearAtlasPressed(ui);
                            ui.hoverWinClose = false;
                        }
                    } else if (pressed == 0) {
                        openConfirmClose(ui, hwnd);
                        return 0;
                    } else if (pressed == 1) {
                        ui.s = SubtitleSettings();
                        ui.dirty = !sameSettings(ui.s, ui.saved);
                        beginFeedback(ui, hwnd, 1, 1600);
                    } else if (pressed == 2) {
                        if (saveUiSettings(hwnd, ui)) beginFeedback(ui, hwnd, 2, 2000);
                    }
                }
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (ui.pressedLang >= 0) {
                int pressed = ui.pressedLang;
                ui.pressedLang = -1;
                ReleaseCapture();
                if (hitLangChip((REAL)up.x, (REAL)up.y) == pressed) {
                    bool* flag = langSetting(ui.s, pressed);
                    *flag = !*flag;
                    ui.dirty = !sameSettings(ui.s, ui.saved);
                    ui.feedback = 0;
                }
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (ui.pressedDisplay >= 0) {
                int pressed = ui.pressedDisplay;
                ui.pressedDisplay = -1;
                ReleaseCapture();
                if (hitDisplayChip((REAL)up.x, (REAL)up.y) == pressed) {
                    ui.s.displayLang = kDisplayCodes[pressed];
                    ui.dirty = !sameSettings(ui.s, ui.saved);
                    ui.feedback = 0;
                }
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (ui.pressedModal >= 0) {
                int pressed = ui.pressedModal;
                ui.pressedModal = -1;
                ReleaseCapture();
                int hit = -1;
                bool over = hitModalButton(ui, (REAL)up.x, (REAL)up.y, hit) && hit == pressed;
                if (over) {
                    if (pressed == 0) {
                        dismissConfirmClose(ui);
                        InvalidateRect(hwnd, NULL, FALSE);
                    } else if (pressed == 1) {
                        dismissConfirmClose(ui);
                        ShowWindow(hwnd, SW_MINIMIZE);
                    } else if (pressed == 2) {
                        dismissConfirmClose(ui);
                        if (ui.dirty) {
                            int r = MessageBoxW(hwnd, L"有尚未保存的更改，要先保存吗？", L"SilverVoice 字幕设置", MB_YESNOCANCEL | MB_ICONQUESTION);
                            if (r == IDCANCEL) { InvalidateRect(hwnd, NULL, FALSE); return 0; }
                            if (r == IDYES && !saveUiSettings(hwnd, ui)) { InvalidateRect(hwnd, NULL, FALSE); return 0; }
                        }
                        DestroyWindow(hwnd);
                    }
                } else {
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
            if (ui.activeSlider >= 0) {
                ui.activeSlider = -1;
                ReleaseCapture();
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (ui.activeSlider >= 0 || ui.pressedButton >= 0 || ui.pressedLang >= 0 || ui.pressedDisplay >= 0 || ui.pressedModal >= 0 ||
                ui.atlasPressedBack || ui.atlasPressedCard >= 0 || ui.atlasPressedCat >= 0 || ui.atlasPressedEdit) {
                ui.activeSlider = -1;
                ui.pressedButton = -1;
                ui.pressedLang = -1;
                ui.pressedDisplay = -1;
                ui.pressedModal = -1;
                clearAtlasPressed(ui);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_MOUSEWHEEL: {
            if (ui.atlasOpen && !ui.confirmClose && ui.atlasChar >= 0) {
                int delta = (short)HIWORD(w);
                if (delta != 0) {
                    ui.atlasScroll -= (delta / WHEEL_DELTA) * 84;
                    clampAtlasScroll(ui);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
            break;
        }
        case WM_SETCURSOR: {
            if (LOWORD(l) == HTCLIENT) {
                POINT p;
                GetCursorPos(&p);
                ScreenToClient(hwnd, &p);
                REAL x = (REAL)(p.x / ui.scale), y = (REAL)(p.y / ui.scale);
                if (ui.confirmClose) {
                    int mb;
                    SetCursor(LoadCursorW(NULL, hitModalButton(ui, x, y, mb) ? IDC_HAND : IDC_ARROW));
                    return TRUE;
                }
                if (ui.atlasOpen) {
                    if (hitAtlasBack(x, y) || hitAtlasEdit(x, y) || (ui.atlasChar < 0 && hitAtlasCard(x, y) >= 0) ||
                        hitAtlasCat(ui, x, y) >= 0 || hitWinClose(x, y))
                        SetCursor(LoadCursorW(NULL, IDC_HAND));
                    else
                        SetCursor(LoadCursorW(NULL, IDC_ARROW));
                    return TRUE;
                }
                int b;
                if (hitSlider(x, y) >= 0 || hitLangChip(x, y) >= 0 || hitDisplayChip(x, y) >= 0 || hitButton(ui, x, y, b) || hitWinClose(x, y)) {
                    SetCursor(LoadCursorW(NULL, IDC_HAND));
                    return TRUE;
                }
                SetCursor(LoadCursorW(NULL, IDC_ARROW));
                return TRUE;
            }
            break;
        }
        case WM_KEYDOWN:
            if (w == VK_ESCAPE) {
                if (ui.confirmClose) { dismissConfirmClose(ui); InvalidateRect(hwnd, NULL, FALSE); }
                else if (ui.atlasOpen) {
                    if (ui.atlasChar >= 0) {
                        ui.atlasChar = -1;
                        ui.atlasCat = 0;
                        ui.atlasScroll = 0;
                    } else {
                        ui.atlasOpen = false;
                        ui.atlasScroll = 0;
                    }
                    clearAtlasHover(ui);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                else openConfirmClose(ui, hwnd);
                return 0;
            }
            if (ui.atlasOpen && !ui.confirmClose) {
                if (w == VK_BACK) {
                    if (ui.atlasChar >= 0) {
                        ui.atlasChar = -1;
                        ui.atlasCat = 0;
                        ui.atlasScroll = 0;
                        clearAtlasHover(ui);
                        InvalidateRect(hwnd, NULL, FALSE);
                    }
                    return 0;
                }
                if (ui.atlasChar >= 0 && ui.atlasChar < (int)g_atlas.size()) {
                    int count = (int)g_atlas[ui.atlasChar].cats.size();
                    if (w == VK_UP) ui.atlasScroll -= 44;
                    else if (w == VK_DOWN) ui.atlasScroll += 44;
                    else if (w == VK_PRIOR) ui.atlasScroll -= 300;
                    else if (w == VK_NEXT) ui.atlasScroll += 300;
                    else if (w == VK_HOME) ui.atlasScroll = 0;
                    else if (w == VK_END) ui.atlasScroll = ui.atlasMaxScroll;
                    else if (w == VK_LEFT && ui.atlasCat > 0) { ui.atlasCat--; ui.atlasScroll = 0; }
                    else if (w == VK_RIGHT && ui.atlasCat + 1 < count) { ui.atlasCat++; ui.atlasScroll = 0; }
                    else return 0;
                    clampAtlasScroll(ui);
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
                return 0;
            }
            if (!ui.confirmClose && !ui.atlasOpen && w == 'S' && (GetKeyState(VK_CONTROL) & 0x8000)) {
                if (saveUiSettings(hwnd, ui)) beginFeedback(ui, hwnd, 2, 2000);
                return 0;
            }
            break;
        case WM_CLOSE:
            openConfirmClose(ui, hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, 1);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

static int runSettings(HINSTANCE hInst)
{
    HWND existing = FindWindowW(kSettingsClass, NULL);
    if (existing) {
        ShowWindow(existing, SW_RESTORE);
        SetForegroundWindow(existing);
        return 0;
    }
    UiState ui;
    ui.saved = loadSettings(config_path());
    ui.s = ui.saved;
    loadVoiceAtlas();
    g_ui = &ui;

    // Scale the whole panel for high-DPI displays, but never larger than the
    // available work area so all controls stay reachable.
    HDC screen = GetDC(NULL);
    int dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(NULL, screen);
    double want = dpi > 0 ? dpi / 96.0 : 1.0;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    double fitW = ((double)(wa.right - wa.left) - 40.0) / (double)kUIW;
    double fitH = ((double)(wa.bottom - wa.top) - 74.0) / (double)kUIH;
    ui.scale = std::min(want, std::min(fitW, fitH));
    if (ui.scale < 0.75) ui.scale = 0.75;
    if (ui.scale > 2.5) ui.scale = 2.5;

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = settingsProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = kSettingsClass;
    wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    RegisterClassExW(&wc);

    int ww = (int)llround(kUIW * ui.scale), wh = (int)llround(kUIH * ui.scale);
    DWORD style = WS_POPUP;
    int wx = wa.left + ((wa.right - wa.left) - ww) / 2;
    int wy = wa.top + ((wa.bottom - wa.top) - wh) / 2;
    HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, kSettingsClass, L"SilverVoice 字幕设置", style, wx, wy, ww, wh, NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;
    int radius = (int)llround(22.0 * ui.scale);
    HRGN region = CreateRoundRectRgn(0, 0, ww + 1, wh + 1, radius * 2, radius * 2);
    if (region) {
        if (!SetWindowRgn(hwnd, region, TRUE)) DeleteObject(region);
    }
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    g_ui = nullptr;
    return 0;
}

// ---------------------------------------------------------------------------

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int)
{
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i + 1 < argc; i += 2) {
        if (wcscmp(argv[i], L"--pid") == 0) g_pid = (DWORD)_wtoi(argv[i + 1]);
        else if (wcscmp(argv[i], L"--config") == 0) g_configFile = argv[i + 1];
    }
    bool settingsMode = false;
    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--settings") == 0) settingsMode = true;
        if (wcscmp(argv[i], L"--force") == 0) g_force = true;
    }
    if (!settingsMode) {
        // A copy named settings.exe (preferred user entry point) opens the panel.
        wchar_t full[MAX_PATH * 2];
        GetModuleFileNameW(NULL, full, MAX_PATH * 2);
        std::wstring base(full);
        size_t slash = base.find_last_of(L"\\/");
        if (slash != std::wstring::npos) base = base.substr(slash + 1);
        std::transform(base.begin(), base.end(), base.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
        if (base == L"settings.exe") settingsMode = true;
    }
    bool dump = argc >= 3 && wcscmp(argv[1], L"--dump") == 0;
    if (!dump && !g_pid) settingsMode = true;

    SetProcessDPIAware();
    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &gsi, NULL) != Ok) { LocalFree(argv); return 1; }
    int rc = 0;
    if (dump) rc = runDump(argc, argv);
    else if (settingsMode) rc = runSettings(hInst);
    else rc = runOverlay(hInst);
    GdiplusShutdown(token);
    LocalFree(argv);
    return rc;
}
