/* SPDX-License-Identifier: GPL-2.0-only
 * CHDPLAY file.264 [pictures per second] [test] - plays an H.264 stream through
 * the BCM70015. No sound. Space pauses, F or a double click is full screen,
 * Esc quits. "test" plays without pacing, logs a CRC of each picture's luma and
 * quits; "quit" stops in mid-stream after 30 pictures; "jump" is "test"
 * with a jump back to the start after 20 pictures; "load"
 * measures how much of the processor playing takes. Log: CHDPLAY.TXT next to the program. */
#include "chdvid.h"
#include "yuv.h"
#include <commdlg.h>
void chd_log(const char *fmt, ...);

static BYTE *g_yuv;                             /* the picture as decoded */
static DWORD *g_rgb;                            /* as shown */
static VID_PIC g_pic;
static HWND g_wnd;
static int g_full, g_paused, g_quit, g_w, g_h;
static WINDOWPLACEMENT g_place;
static BITMAPINFO g_bi;
static DWORD g_crc[256];

/* YUY2 to 32-bit colour at window size, nearest point */
static void convert(int dw, int dh)
{
    static DWORD line[1920 + 8];
    static WORD at[2048];
    static int kw, kd;
    int x, y, sw = g_pic.width, sh = g_pic.height;
    if (kw != sw || kd != dw) {
        for (x = 0; x < dw; x++) at[x] = (WORD)(x * sw / dw);
        kw = sw; kd = dw;
    }
    for (y = 0; y < dh; y++) {
        DWORD *d = g_rgb + y * dw;
        yuy2_rgb32(line, g_yuv + (y * sh / dh) * sw * 2, sw, sh >= 720);
        for (x = 0; x < dw; x++) d[x] = line[at[x]];
    }
    yuv_done();
}

static void fit(int *x, int *y, int *w, int *h) /* the picture's place in the window */
{
    RECT r;
    GetClientRect(g_wnd, &r);
    *w = r.right; *h = r.bottom;
    if (g_pic.width) {
        if (r.right * (int)g_pic.height > r.bottom * (int)g_pic.width) *w = r.bottom * g_pic.width / g_pic.height;
        else *h = r.right * g_pic.height / g_pic.width;
    }
    if (*w > 1920) *w = 1920;
    if (*h > 1200) *h = 1200;
    *x = (r.right - *w) / 2; *y = (r.bottom - *h) / 2;
}

static void show(void)
{
    int x, y, w, h;
    HDC dc;
    fit(&x, &y, &w, &h);
    if (w < 1 || h < 1 || !g_pic.width) return;
    if (w != g_w || h != g_h) { g_w = w; g_h = h; InvalidateRect(g_wnd, 0, TRUE); UpdateWindow(g_wnd); }
    convert(w, h);
    g_bi.bmiHeader.biSize = 40; g_bi.bmiHeader.biWidth = w; g_bi.bmiHeader.biHeight = -h;
    g_bi.bmiHeader.biPlanes = 1; g_bi.bmiHeader.biBitCount = 32;
    dc = GetDC(g_wnd);
    SetDIBitsToDevice(dc, x, y, w, h, 0, 0, 0, h, g_rgb, &g_bi, 0);
    ReleaseDC(g_wnd, dc);
}

static void toggle_full(void)
{
    g_full = !g_full;
    if (g_full) {
        g_place.length = sizeof g_place;
        GetWindowPlacement(g_wnd, &g_place);
        SetWindowLongA(g_wnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(g_wnd, HWND_TOPMOST, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), SWP_FRAMECHANGED);
    } else {
        SetWindowLongA(g_wnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPos(g_wnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED);
        SetWindowPlacement(g_wnd, &g_place);
    }
}

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b)
{
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(w, &ps);
        EndPaint(w, &ps);
        if (g_paused) show();
        return 0; }
    case WM_LBUTTONDBLCLK: toggle_full(); return 0;
    case WM_KEYDOWN:
        if (a == VK_ESCAPE) g_quit = 1;
        else if (a == VK_SPACE) g_paused = !g_paused;
        else if (a == 'F') toggle_full();
        return 0;
    case WM_CLOSE: g_quit = 1; return 0;
    }
    return DefWindowProcA(w, m, a, b);
}

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
}

/* a thread that only gets the time nobody else wants: how far it counts, against
 * how far it counts on an idle machine, is the free share of the processor */
static volatile DWORD g_spin;
static DWORD g_rate;                            /* counts in 1000 ms when idle */
__attribute__((noreturn)) static DWORD WINAPI spin(void *p)
{
    (void)p;
    for (;;) g_spin++;
}

static DWORD luma_crc(void)
{
    DWORD c = 0xFFFFFFFF, k, n = g_pic.width * g_pic.height;
    for (k = 0; k < n; k++) c = g_crc[(c ^ g_yuv[k * 2]) & 255] ^ (c >> 8);
    return ~c;
}

static int play(HANDLE f, DWORD fps100, int test)
{
    static BYTE in[VID_CHUNK];
    DWORD have = 0, n = 0, shown = 0, dropped = 0, t0 = 0, last = GetTickCount(), draw = 0, copy = 0, maxlate = 0;
    int eof = 0, sent_end = 0, ready = 0, ok = 1;
    DWORD stop = 0, spin0 = 0;
    while (!g_quit) {
        DWORD now = GetTickCount();
        int idle = 1;
        pump();
        if (g_paused) { if (!stop) stop = now; Sleep(10); continue; }
        if (stop) { t0 += now - stop; last = now; stop = 0; }
        if (!vid_poll()) { ok = 0; break; }
        if (!have && !eof) { ReadFile(f, in, sizeof in, &have, 0); if (!have) eof = 1; }
        if (have && vid_can_send(have + 16)) { vid_send(in, have); have = 0; idle = 0; last = now; }
        if (eof && !have && !sent_end && vid_can_send(512)) { vid_send_end(); sent_end = 1; idle = 0; last = now; }
        if (!ready) {
            DWORD t = GetTickCount();
            if (vid_picture(g_yuv, 1920 * 1088 * 2, &g_pic)) {
                copy += GetTickCount() - t;
                if (!n) { t0 = GetTickCount(); spin0 = g_spin; chd_log("first picture %lux%lu", g_pic.width, g_pic.height); }
                ready = 1; idle = 0; last = now;
            }
        }
        if (ready && test == 4 && n == 20) {      /* begin again; the rest is as for "test" */
            chd_log("jump");
            SetFilePointer(f, 0, 0, FILE_BEGIN);
            have = eof = sent_end = ready = 0; n = 0; test = 1;
            if (!vid_restart()) { ok = 0; break; }
            chd_log("jumped");
        } else if (ready && (test == 1 || test == 4)) {
            chd_log("pic %lu number %lu crc %08lx", n, g_pic.number, luma_crc());
            n++; ready = 0;
        } else if (ready) {
            LONG late = (LONG)(GetTickCount() - (t0 + n * 100000 / fps100));
            if (late >= 0) {
                if ((DWORD)late > maxlate) maxlate = late;
                if (late > (LONG)(200000 / fps100)) dropped++;    /* two pictures behind: skip drawing */
                else { DWORD t = GetTickCount(); show(); draw += GetTickCount() - t; shown++; }
                n++; ready = 0; idle = 0;
            }
        }
        if (test == 2 && n >= 30) break;
        if (!ready && sent_end && vid_ended()) break;
        if (now - last > 4000) { chd_log("nothing for 4 s, end marker %s", sent_end ? "sent" : "not sent"); break; }
        if (idle) Sleep(1);
    }
    t0 = GetTickCount() - t0;
    if (g_rate && t0 > 100) {
        DWORD idle = (g_spin - spin0) / (t0 / 10) * 100 / (g_rate / 100);
        chd_log("processor: %lu%% busy", idle > 100 ? 0 : 100 - idle);
    }
    chd_log("%lu pictures in %lu ms: %lu shown, %lu skipped; copying %lu ms, drawing %lu ms at %dx%d, latest %lu ms behind",
            n, t0, shown, dropped, copy, draw, g_w, g_h, maxlate);
    return ok && n;
}

void __stdcall start(void)
{
    static char folder[MAX_PATH], file[MAX_PATH], log[MAX_PATH + 16];
    char *a = GetCommandLineA(), *q;
    WNDCLASSA wc;
    HANDLE f;
    DWORD i, j, c, fps100 = 2500;
    int test = 0, ok;
    if (*a == '"') { a++; while (*a && *a != '"') a++; if (*a) a++; }
    else while (*a && *a != ' ') a++;
    while (*a == ' ') a++;
    q = file;
    if (*a == '"') { a++; while (*a && *a != '"') *q++ = *a++; if (*a) a++; }
    else while (*a && *a != ' ') *q++ = *a++;
    while (*a == ' ') a++;
    if (*a >= '0' && *a <= '9') {
        for (c = 0; *a >= '0' && *a <= '9'; a++) c = c * 10 + *a - '0';
        fps100 = c * 100;
        if (*a == '.') for (j = 10, a++; *a >= '0' && *a <= '9'; a++, j /= 10) fps100 += (*a - '0') * j;
    }
    while (*a == ' ') a++;
    if (*a == 't') test = 1;
    if (*a == 'q') test = 2;
    if (*a == 'l') test = 3;
    if (*a == 'j') test = 4;
    if (!fps100) fps100 = 2500;
    if (!file[0]) {
        OPENFILENAMEA o;
        memset(&o, 0, sizeof o);
        o.lStructSize = sizeof o; o.lpstrFilter = "H.264 streams\0*.264;*.h264;*.avc\0All files\0*.*\0";
        o.lpstrFile = file; o.nMaxFile = sizeof file; o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
        if (!GetOpenFileNameA(&o)) ExitProcess(0);
    }
    for (i = 0; i < 256; i++) {
        for (c = i, j = 0; j < 8; j++) c = c & 1 ? (c >> 1) ^ 0xEDB88320ul : c >> 1;
        g_crc[i] = c;
    }
    GetModuleFileNameA(0, folder, sizeof folder);
    GetShortPathNameA(folder, folder, sizeof folder);
    for (q = folder; *q; q++) ;
    while (q > folder && *q != '\\') q--;
    *q = 0;
    wsprintfA(log, "%s\\CHDPLAY.TXT", folder);
    f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, 0);
    if (f == INVALID_HANDLE_VALUE) { MessageBoxA(0, "The file cannot be opened.", "Crystal HD player", MB_ICONWARNING); ExitProcess(2); }
    g_yuv = VirtualAlloc(0, 1920 * 1088 * 2, MEM_COMMIT, PAGE_READWRITE);
    g_rgb = VirtualAlloc(0, 1920 * 1200 * 4, MEM_COMMIT, PAGE_READWRITE);
    if (!g_yuv || !g_rgb) ExitProcess(3);
    if (test == 3) {
        DWORD t, id;
        SetThreadPriority(CreateThread(0, 0, spin, 0, 0, &id), THREAD_PRIORITY_IDLE);
        Sleep(300);
        t = GetTickCount(); c = g_spin;
        Sleep(1000);
        g_rate = (g_spin - c) / ((GetTickCount() - t) / 10) * 100;
    }
    ok = vid_open(folder, log);
    if (ok) {
        memset(&wc, 0, sizeof wc);
        wc.style = CS_DBLCLKS; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleA(0);
        wc.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW); wc.hbrBackground = GetStockObject(BLACK_BRUSH);
        wc.lpszClassName = "CHDPLAY";
        RegisterClassA(&wc);
        g_wnd = CreateWindowExA(0, "CHDPLAY", "Crystal HD player", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                40, 40, 720, 440, 0, 0, wc.hInstance, 0);
        ok = play(f, fps100, test);
        DestroyWindow(g_wnd);
    }
    chd_log(ok ? "RESULT: PASS" : "RESULT: FAIL");
    vid_close();
    if (!ok && !test) MessageBoxA(0, vid_busy() ? "Another program is using the video chip." :
        "The video chip could not play this. Details are in CHDPLAY.TXT.", "Crystal HD player", MB_ICONWARNING);
    ExitProcess(ok ? 0 : 1);
}
