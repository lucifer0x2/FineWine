#include "viewer.hpp"
#include "gpu.hpp"
#include <algorithm>
#include <cstdio>
#include <vector>
#include <windowsx.h>

LRESULT CALLBACK Viewer::procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto self = reinterpret_cast<Viewer *>(GetWindowLongPtrA(window, GWLP_USERDATA));
    if (!self) return DefWindowProcA(window, message, w, l);
    const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    switch (message) {
    case WM_LBUTTONDOWN:
        SetCapture(window);
        self->lastX = x, self->lastY = y;
        return 0;
    case WM_LBUTTONUP: ReleaseCapture(); return 0;
    case WM_MOUSEMOVE:
        if (w & MK_LBUTTON) {
            self->yaw -= float(x-self->lastX)*.005f;
            self->pitch = clamp(self->pitch + float(y-self->lastY)*.004f, -.5f, .8f);
            self->lastX = x, self->lastY = y;
        }
        return 0;
    case WM_MOUSEWHEEL:
        self->zoom = clamp(self->zoom*std::exp(-float(GET_WHEEL_DELTA_WPARAM(w))*.0012f), .4f, 2.6f);
        return 0;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE || w == 'Q') DestroyWindow(window);
        if (w == VK_SPACE) self->paused = !self->paused;
        if (w == 'H') self->hud = !self->hud;
        if (w == 'R') self->yaw = self->pitch = 0, self->zoom = 1;
        return 0;
    case WM_INPUT:
        self->hand.input(l);
        return DefWindowProcA(window, message, w, l);
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(window, message, w, l);
}

struct Display { RECT area, whole; int refresh; bool primary; };

static BOOL CALLBACK collect(HMONITOR monitor, HDC, RECT *, LPARAM out) {
    MONITORINFOEXA info{};
    info.cbSize = sizeof info;
    DEVMODEA mode{};
    mode.dmSize = sizeof mode;
    if (GetMonitorInfoA(monitor, &info) && EnumDisplaySettingsA(info.szDevice, ENUM_CURRENT_SETTINGS, &mode)) {
        auto &all = *reinterpret_cast<std::vector<Display> *>(out);
        const bool primary = info.dwFlags & MONITORINFOF_PRIMARY;
        all.insert(primary ? all.begin() : all.end(), {info.rcWork, info.rcMonitor, int(mode.dmDisplayFrequency), primary});
    }
    return TRUE;
}

// Benchmarks never take the keyboard focus. Only the interactive mode does.
void Viewer::open(int width, int height, int monitor, bool activate, bool whole) {
    SetProcessDPIAware();
    WNDCLASSA c{};
    c.lpfnWndProc = procedure;
    c.hInstance = GetModuleHandleA(nullptr);
    c.hCursor = LoadCursor(nullptr, IDC_ARROW);
    c.lpszClassName = "IdvBench";
    RegisterClassA(&c);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r{0, 0, width, height};
    AdjustWindowRect(&r, style, FALSE);
    std::vector<Display> displays;
    EnumDisplayMonitors(nullptr, nullptr, collect, LPARAM(&displays));
    if (size_t(monitor) >= displays.size()) fail("Display %d does not exist, %zu found", monitor, displays.size());
    const RECT area = displays[size_t(monitor)].area;
    refresh = displays[size_t(monitor)].refresh;
    const int w = int(r.right-r.left), h = int(r.bottom-r.top);
    const int x = int(area.left) + std::max(0, int(area.right-area.left)-w)/2;
    const int y = int(area.top) + std::max(0, int(area.bottom-area.top)-h)/2;
    printf("Display %d: %ldx%ld work area at %ld,%ld, %d Hz\n", monitor, area.right-area.left, area.bottom-area.top,
           area.left, area.top, refresh);
    window = CreateWindowExA(activate ? 0 : WS_EX_NOACTIVATE, c.lpszClassName, "FineWine render benchmark", style,
                             x, y, w, h, nullptr, nullptr, c.hInstance, nullptr);
    if (window && whole) {
        const RECT &m = displays[size_t(monitor)].whole;
        SetWindowLongA(window, GWL_STYLE, LONG(WS_POPUP));
        SetWindowPos(window, HWND_TOPMOST, m.left, m.top, m.right-m.left, m.bottom-m.top, SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    if (!window) fail("Cannot create the window");
    SetWindowLongPtrA(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    ShowWindow(window, activate ? SW_SHOW : SW_SHOWNOACTIVATE);
}

bool Viewer::pump() {
    MSG m;
    while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) {
        if (m.message == WM_QUIT) return false;
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return true;
}

void Viewer::apply(Moment &m) {
    if (yaw == 0 && pitch == 0 && zoom == 1) return;
    V3 d = m.eye - m.target;
    float flat = std::sqrt(d.x*d.x + d.z*d.z), distance = length(d)*zoom;
    float turn = std::atan2(d.x, d.z) + yaw, rise = clamp(std::atan2(d.y, flat) + pitch, .03f, 1.45f);
    m.eye = m.target + V3{std::sin(turn)*std::cos(rise), std::sin(rise), std::cos(turn)*std::cos(rise)}*distance;
    m.focus = distance;
}
