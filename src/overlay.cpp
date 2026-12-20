// overlay.cpp - SilverVoice external subtitle overlay
// A click-through, topmost, per-pixel-alpha layered window rendered with GDI+.
// Reads cues from the shared-memory block written by vsub.dll.
#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <stdint.h>
#include <stdio.h>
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
static DWORD g_pid = 0;
static bool g_dumpMode = false;
static bool g_force = false;

struct Box {
    Bitmap* bmp = nullptr;
    int w = 0, h = 0;
    ~Box() { delete bmp; }
};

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

// Native-style subtitles: plain light text with a thin dark outline and soft
// shadow, no plate behind it. Lines are wrapped to the safe text width.
static Box* renderBox(const std::wstring& text, int fontPx, int maxTextW)
{
    Box* box = new Box();
    const wchar_t* families[] = { L"Noto Sans SC", L"Microsoft YaHei UI", L"Microsoft YaHei", L"SimHei" };
    FontFamily* fam = nullptr;
    for (int i = 0; i < 4; i++) {
        FontFamily* f = new FontFamily(families[i]);
        if (f->IsAvailable()) { fam = f; break; }
        delete f;
    }
    if (!fam) fam = new FontFamily(L"Arial");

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
    int padX = (int)(fontPx * 0.45f + 0.5f);
    int padY = (int)(fontPx * 0.36f + 0.5f);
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
    g.TranslateTransform((REAL)padX - all.X, (REAL)padY - all.Y);

    // Faint dark halo sitting slightly low, then a thin outline and warm-white
    // fill (#EFEFEF), matching the game's plain outlined dialogue text.
    {
        GraphicsState gs = g.Save();
        g.TranslateTransform(0.0f, fontPx * 0.04f);
        Pen halo(Color(66, 8, 7, 8), (REAL)fontPx * 0.15f);
        halo.SetLineJoin(LineJoinRound);
        for (size_t i = 0; i < paths.size(); i++) g.DrawPath(&halo, paths[i]);
        g.Restore(gs);
    }
    {
        Pen edge(Color(250, 14, 12, 10), (REAL)fontPx * 0.105f);
        edge.SetLineJoin(LineJoinRound);
        for (size_t i = 0; i < paths.size(); i++) g.DrawPath(&edge, paths[i]);
    }
    SolidBrush fg(Color(255, 239, 239, 239));
    for (size_t i = 0; i < paths.size(); i++) {
        g.FillPath(&fg, paths[i]);
        delete paths[i];
    }
    // fam is intentionally kept alive until process exit: GDI+ font objects may
    // still reference the family while Graphics unwinds, and cues are infrequent.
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
    int fontPx = 34;
    int maxTextW = 1400;
    int bottomMargin = 100;
    int padX = 0, padY = 0;
};

static void hide(State& st)
{
    if (st.shown && st.hwnd) {
        ShowWindow(st.hwnd, SW_HIDE);
        st.shown = false;
    }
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
    POINT dst = { st.mon.left + (st.mon.width - st.box->w) / 2, st.mon.top + st.mon.height - st.bottomMargin - st.box->h };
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

static int runDump(int argc, wchar_t** argv)
{
    if (argc < 4) return 2;
    std::wstring text = argv[3];
    int fontPx = 34;
    int maxTextW = 1400;
    if (argc >= 6) { fontPx = _wtoi(argv[4]); maxTextW = _wtoi(argv[5]); }
    Box* box = renderBox(text, fontPx, maxTextW);
    CLSID png;
    bool ok = getPngClsid(&png) == 0 && box->bmp->Save(argv[2], &png, NULL) == Ok;
    fwprintf(stdout, L"dump ok=%d box=%dx%d\n", ok ? 1 : 0, box->w, box->h);
    delete box;
    return ok ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int)
{
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i + 1 < argc; i += 2) {
        if (wcscmp(argv[i], L"--pid") == 0) g_pid = (DWORD)_wtoi(argv[i + 1]);
    }
    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--force") == 0) g_force = true;
    }
    bool dump = argc >= 3 && wcscmp(argv[1], L"--dump") == 0;
    SetProcessDPIAware();
    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &gsi, NULL) != Ok) return 1;
    if (dump) {
        int rc = runDump(argc, argv);
        GdiplusShutdown(token);
        return rc;
    }
    if (!g_pid) { GdiplusShutdown(token); return 2; }

    State st;
    if (!game_monitor(g_pid, st.mon)) {
        st.mon.left = 0; st.mon.top = 0;
        st.mon.width = GetSystemMetrics(SM_CXSCREEN);
        st.mon.height = GetSystemMetrics(SM_CYSCREEN);
    }
    st.fontPx = (int)(st.mon.height * 0.029f + 0.5f);
    if (st.fontPx < 24) st.fontPx = 24;
    st.maxTextW = (int)(st.mon.width * 0.76f);
    st.bottomMargin = (int)(st.mon.height * 0.125f);
    st.padX = (int)(st.fontPx * 1.05f);
    st.padY = (int)(st.fontPx * 0.52f);
    auto applyLayout = [&]() {
        st.fontPx = (int)(st.mon.height * 0.029f + 0.5f);
        if (st.fontPx < 24) st.fontPx = 24;
        st.maxTextW = (int)(st.mon.width * 0.76f);
        st.bottomMargin = (int)(st.mon.height * 0.125f);
        st.padX = (int)(st.fontPx * 1.05f);
        st.padY = (int)(st.fontPx * 0.52f);
    };

    wchar_t name[128];
    _snwprintf(name, 127, L"Local\\SilverVoiceSubtitle_%lu", (unsigned long)g_pid);
    st.mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
    if (!st.mapping) { GdiplusShutdown(token); return 3; }
    st.sh = (VsubShared*)MapViewOfFile(st.mapping, FILE_MAP_READ, 0, 0, sizeof(VsubShared));
    if (!st.sh) { CloseHandle(st.mapping); GdiplusShutdown(token); return 4; }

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
    if (!st.hwnd) { UnmapViewOfFile(st.sh); CloseHandle(st.mapping); GdiplusShutdown(token); return 5; }

    ULONGLONG launched = GetTickCount64();
    ULONGLONG lastAliveCheck = launched;
    ULONGLONG lastMonitorCheck = 0;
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
                applyLayout();
                if (st.box && !st.text.empty()) {
                    delete st.box;
                    st.box = renderBox(st.text, st.fontPx, st.maxTextW);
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
            st.box = renderBox(st.text, st.fontPx, st.maxTextW);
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
    GdiplusShutdown(token);
    LocalFree(argv);
    return 0;
}
