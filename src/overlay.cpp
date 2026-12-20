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
};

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
    return s;
}

static bool sameSettings(const SubtitleSettings& a, const SubtitleSettings& b)
{
    return a.fontScale == b.fontScale && a.outline == b.outline &&
           a.backing == b.backing && a.posX == b.posX &&
           a.bottomTenths == b.bottomTenths;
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
    fprintf(f, "font_size=%d\r\n", s.fontScale);
    fprintf(f, "outline=%d\r\n", s.outline);
    fprintf(f, "backing=%d\r\n", s.backing);
    fprintf(f, "position_x=%d\r\n", s.posX);
    fprintf(f, "bottom_pct=%.1f\r\n", s.bottomTenths / 10.0);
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

static const int kUIW = 940;
static const int kUIH = 700;
static const int kSliderCount = 5;
static const REAL kTrackX0 = 44.0f;
static const REAL kTrackX1 = 896.0f;
static const int kRowsY = 338;
static const int kRowGap = 54;
static const int kTrackOffsetY = 38;
static const int kBtnY = 630;
static const int kBtnH = 42;
static const int kBtnCloseX = 468;
static const int kBtnCloseW = 108;
static const int kBtnResetX = 588;
static const int kBtnResetW = 132;
static const int kBtnSaveX = 732;
static const int kBtnSaveW = 172;

struct UiState {
    SubtitleSettings s;
    SubtitleSettings saved;
    bool dirty = false;
    int activeSlider = -1;
    int hoverButton = -1;
    int hoverSlider = -1;
    double scale = 1.0;
    std::wstring status;
    bool statusError = false;
};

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

static void uiText(Graphics& g, const std::wstring& s, REAL px, int style, Color col,
                   REAL x, REAL y, REAL w, REAL h, StringAlignment align = StringAlignmentNear)
{
    Font font(subtitle_family(), px, style, UnitPixel);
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

static void drawSlider(Graphics& g, const UiState& ui, int idx)
{
    int lo, hi, step;
    sliderSpec(idx, lo, hi, step);
    int v = clampInt(sliderValue(ui.s, idx), lo, hi);
    REAL frac = hi == lo ? 0.0f : (REAL)(v - lo) / (REAL)(hi - lo);
    int rowY = kRowsY + idx * kRowGap;
    bool hover = ui.hoverSlider == idx || ui.activeSlider == idx;

    uiText(g, sliderLabel(idx), 16.5f, FontStyleRegular, rgba(217, 221, 229),
           44.0f, (REAL)rowY, 520.0f, 26.0f);
    uiText(g, sliderValueText(ui.s, idx), 17.0f, FontStyleBold, rgba(236, 204, 128),
           526.0f, (REAL)rowY, 370.0f, 26.0f, StringAlignmentFar);

    REAL y = (REAL)(rowY + kTrackOffsetY);
    REAL kx = kTrackX0 + (kTrackX1 - kTrackX0) * frac;
    Pen track(rgba(62, 67, 80), 7.0f);
    track.SetStartCap(LineCapRound);
    track.SetEndCap(LineCapRound);
    g.DrawLine(&track, PointF(kTrackX0, y), PointF(kTrackX1, y));
    if (frac > 0.0f) {
        Pen fill(rgba(226, 190, 112), 7.0f);
        fill.SetStartCap(LineCapRound);
        fill.SetEndCap(LineCapRound);
        g.DrawLine(&fill, PointF(kTrackX0, y), PointF(kx, y));
    }
    // Thumb: soft dark halo, warm gold rim and a light centre.
    SolidBrush halo(rgba(226, 190, 112, hover ? 58 : 34));
    g.FillEllipse(&halo, kx - 15.0f, y - 15.0f, 30.0f, 30.0f);
    SolidBrush rim(rgba(240, 211, 144));
    g.FillEllipse(&rim, kx - 9.5f, y - 9.5f, 19.0f, 19.0f);
    SolidBrush core(rgba(255, 249, 234));
    g.FillEllipse(&core, kx - 5.5f, y - 5.5f, 11.0f, 11.0f);
}

static void drawButton(Graphics& g, int x, int y, int w, int h, const std::wstring& label, int kind, bool hover)
{
    RectF r((REAL)x, (REAL)y, (REAL)w, (REAL)h);
    GraphicsPath p;
    addRoundRect(p, r, 10.0f);
    if (kind == 1) {
        SolidBrush fill(hover ? rgba(244, 210, 134) : rgba(230, 195, 117));
        g.FillPath(&fill, &p);
        uiText(g, label, 17.0f, FontStyleBold, rgba(35, 29, 18), (REAL)x, (REAL)y, (REAL)w, (REAL)h, StringAlignmentCenter);
    } else {
        SolidBrush fill(hover ? rgba(49, 53, 64) : rgba(38, 42, 52));
        g.FillPath(&fill, &p);
        Pen border(hover ? rgba(92, 99, 116) : rgba(67, 72, 86), 1.2f);
        g.DrawPath(&border, &p);
        uiText(g, label, 16.5f, FontStyleRegular, rgba(231, 233, 238), (REAL)x, (REAL)y, (REAL)w, (REAL)h, StringAlignmentCenter);
    }
}

static void drawPreview(Graphics& g, const UiState& ui)
{
    RectF card(36.0f, 96.0f, 868.0f, 216.0f);
    GraphicsPath clip;
    addRoundRect(clip, card, 14.0f);
    GraphicsState saved = g.Save();
    g.SetClip(&clip);

    // Original, procedurally drawn warm scene so the preview stays self-contained
    // and shows how the subtitle reads over bright and busy in-game backgrounds.
    LinearGradientBrush sky(PointF(card.X, card.Y), PointF(card.X, card.Y + card.Height),
                            rgba(112, 137, 158), rgba(225, 194, 148));
    g.FillRectangle(&sky, card);
    SolidBrush sun(rgba(255, 238, 196, 88));
    g.FillEllipse(&sun, card.X + 650.0f, card.Y - 24.0f, 190.0f, 190.0f);
    SolidBrush sunCore(rgba(255, 246, 217, 95));
    g.FillEllipse(&sunCore, card.X + 705.0f, card.Y + 31.0f, 80.0f, 80.0f);
    // Distant silhouettes and a sunlit paving plane.
    SolidBrush farBrush(rgba(83, 72, 78, 120));
    g.FillRectangle(&farBrush, card.X, card.Y + 88.0f, 172.0f, 128.0f);
    g.FillRectangle(&farBrush, card.X + 26.0f, card.Y + 60.0f, 72.0f, 156.0f);
    g.FillRectangle(&farBrush, card.X + 526.0f, card.Y + 104.0f, 150.0f, 112.0f);
    g.FillRectangle(&farBrush, card.X + 700.0f, card.Y + 78.0f, 168.0f, 138.0f);
    SolidBrush warm(rgba(150, 111, 85, 105));
    g.FillRectangle(&warm, card.X, card.Y + 152.0f, card.Width, 64.0f);
    SolidBrush light(rgba(255, 218, 160, 30));
    PointF beam[] = { PointF(card.X + 510.0f, card.Y), PointF(card.X + 690.0f, card.Y),
                      PointF(card.X + 420.0f, card.Y + card.Height), PointF(card.X + 190.0f, card.Y + card.Height) };
    g.FillPolygon(&light, beam, 4);
    // A few bright specks and paving seams to imitate a detailed game frame.
    SolidBrush seam(rgba(255, 231, 191, 24));
    for (int i = 0; i < 7; i++) g.FillRectangle(&seam, card.X + 48.0f + i * 132.0f, card.Y + 162.0f, 2.0f, 54.0f);
    Pen lit(rgba(70, 54, 45, 84), 1.2f);
    g.DrawLine(&lit, card.X + 330.0f, card.Y + 48.0f, card.X + 330.0f, card.Y + 152.0f);
    g.DrawLine(&lit, card.X + 318.0f, card.Y + 60.0f, card.X + 342.0f, card.Y + 60.0f);
    SolidBrush lamp(rgba(255, 232, 165, 110));
    g.FillEllipse(&lamp, card.X + 320.0f, card.Y + 48.0f, 20.0f, 24.0f);

    // Subtitle rendered by the exact same renderer as the in-game overlay.
    static const std::wstring sample = L"主人，今天也要一起出门吗？";
    int base = 31;
    int px = (base * ui.s.fontScale + 50) / 100;
    if (px < 12) px = 12;
    int maxW = (int)(card.Width * 0.82f);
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
    Pen outline(rgba(82, 85, 99, 185), 1.2f);
    g.DrawPath(&outline, &clip);
}

static void drawSettings(Graphics& g, const UiState& ui)
{
    g.Clear(rgba(22, 24, 30));
    // Subtle header glow.
    LinearGradientBrush glow(PointF(0, 0), PointF(0, 104), rgba(38, 38, 43), rgba(22, 24, 30));
    g.FillRectangle(&glow, 0.0f, 0.0f, (REAL)kUIW, 104.0f);
    SolidBrush gold(rgba(230, 195, 117));
    g.FillRectangle(&gold, 36.0f, 25.0f, 4.0f, 30.0f);
    uiText(g, L"SilverVoice 字幕设置", 29.0f, FontStyleBold, rgba(244, 240, 232), 54.0f, 18.0f, 620.0f, 42.0f);
    uiText(g, L"日 / 英 / 韩语音的中文字幕  ·  可读性与显示位置", 15.0f, FontStyleRegular, rgba(158, 164, 178), 54.0f, 59.0f, 700.0f, 25.0f);
    uiText(g, L"v1.3.0", 15.0f, FontStyleBold, rgba(230, 195, 117), 806.0f, 34.0f, 98.0f, 24.0f, StringAlignmentFar);

    drawPreview(g, ui);

    for (int i = 0; i < kSliderCount; i++) drawSlider(g, ui, i);

    drawButton(g, kBtnCloseX, kBtnY, kBtnCloseW, kBtnH, L"关闭", 0, ui.hoverButton == 0);
    drawButton(g, kBtnResetX, kBtnY, kBtnResetW, kBtnH, L"恢复默认", 0, ui.hoverButton == 1);
    drawButton(g, kBtnSaveX, kBtnY, kBtnSaveW, kBtnH, L"保存并应用", 1, ui.hoverButton == 2);

    if (ui.dirty) {
        uiText(g, L"预览已更改，保存后游戏内字幕立即更新", 14.5f, FontStyleRegular, rgba(230, 195, 117), 44.0f, kBtnY + 5.0f, 410.0f, kBtnH - 10.0f);
    } else {
        uiText(g, L"已保存，游戏内字幕会实时更新", 14.5f, FontStyleRegular, rgba(143, 169, 154), 44.0f, kBtnY + 5.0f, 410.0f, kBtnH - 10.0f);
    }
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
    if (x >= kBtnCloseX && x <= kBtnCloseX + kBtnCloseW) { which = 0; return true; }
    if (x >= kBtnResetX && x <= kBtnResetX + kBtnResetW) { which = 1; return true; }
    if (x >= kBtnSaveX && x <= kBtnSaveX + kBtnSaveW) { which = 2; return true; }
    return false;
}

static int hitSlider(REAL x, REAL y)
{
    for (int i = 0; i < kSliderCount; i++) {
        REAL rowY = (REAL)(kRowsY + i * kRowGap + kTrackOffsetY);
        if (x >= kTrackX0 - 18.0f && x <= kTrackX1 + 18.0f && y >= rowY - 18.0f && y <= rowY + 18.0f) return i;
    }
    return -1;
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
    }
}

static void updateHover(UiState& ui, HWND hwnd, REAL x, REAL y)
{
    int hb = -1;
    hitButton(ui, x, y, hb);
    int hs = hitSlider(x, y);
    if (hb != ui.hoverButton || hs != ui.hoverSlider) {
        ui.hoverButton = hb;
        ui.hoverSlider = hs;
        InvalidateRect(hwnd, NULL, FALSE);
    }
}

static LRESULT CALLBACK settingsProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    UiState& ui = *g_ui;
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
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
            drawSettings(g, ui);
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
            int btn = -1;
            if (hitButton(ui, (REAL)p.x, (REAL)p.y, btn)) {
                if (btn == 0) { SendMessageW(hwnd, WM_CLOSE, 0, 0); }
                else if (btn == 1) {
                    ui.s = SubtitleSettings();
                    ui.dirty = !sameSettings(ui.s, ui.saved);
                    InvalidateRect(hwnd, NULL, FALSE);
                } else if (btn == 2) {
                    if (saveUiSettings(hwnd, ui)) InvalidateRect(hwnd, NULL, FALSE);
                }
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
            if (ui.activeSlider >= 0) {
                dragSliderTo(ui, (REAL)p.x);
                InvalidateRect(hwnd, NULL, FALSE);
            } else {
                updateHover(ui, hwnd, (REAL)p.x, (REAL)p.y);
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (ui.activeSlider >= 0) {
                ui.activeSlider = -1;
                ReleaseCapture();
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (ui.activeSlider >= 0) { ui.activeSlider = -1; InvalidateRect(hwnd, NULL, FALSE); }
            return 0;
        case WM_SETCURSOR: {
            if (LOWORD(l) == HTCLIENT) {
                POINT p;
                GetCursorPos(&p);
                ScreenToClient(hwnd, &p);
                REAL x = (REAL)(p.x / ui.scale), y = (REAL)(p.y / ui.scale);
                int b;
                if (hitSlider(x, y) >= 0 || hitButton(ui, x, y, b)) {
                    SetCursor(LoadCursorW(NULL, IDC_HAND));
                    return TRUE;
                }
                SetCursor(LoadCursorW(NULL, IDC_ARROW));
                return TRUE;
            }
            break;
        }
        case WM_KEYDOWN:
            if (w == VK_ESCAPE) { SendMessageW(hwnd, WM_CLOSE, 0, 0); return 0; }
            if (w == 'S' && (GetKeyState(VK_CONTROL) & 0x8000)) {
                if (saveUiSettings(hwnd, ui)) InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            break;
        case WM_CLOSE:
            if (ui.dirty) {
                int r = MessageBoxW(hwnd, L"有尚未保存的更改，要先保存吗？", L"SilverVoice 字幕设置", MB_YESNOCANCEL | MB_ICONQUESTION);
                if (r == IDCANCEL) return 0;
                if (r == IDYES) {
                    if (!saveUiSettings(hwnd, ui)) return 0;
                }
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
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
    wc.lpfnWndProc = settingsProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = kSettingsClass;
    wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    RegisterClassExW(&wc);

    RECT wr = { 0, 0, (LONG)llround(kUIW * ui.scale), (LONG)llround(kUIH * ui.scale) };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    int wx = wa.left + ((wa.right - wa.left) - ww) / 2;
    int wy = wa.top + ((wa.bottom - wa.top) - wh) / 2;
    HWND hwnd = CreateWindowExW(0, kSettingsClass, L"SilverVoice 字幕设置", style, wx, wy, ww, wh, NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;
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
