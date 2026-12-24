#include "hand.hpp"
#include "gpu.hpp"
#include "pacer.hpp"
#include <thread>

double Hand::path(double t, int axis) {
    if (t <= 0) return 0;
    const double in = t < 1 ? t*t*(3-2*t) : 1; // softly from rest
    if (axis) return in*(90*std::sin(t*1.9) + 25*std::sin(t*5.3));
    return in*(260*std::sin(t*1.3) + 110*std::sin(t*3.7)); // stays within a screen, for the pointer
}

int Hand::drive(double start, double seconds) {
    long sentX = 0, sentY = 0;
    timeBeginPeriod(1);
    for (double next = start;; next += 4) {
        while (milliseconds() < next) Sleep(next - milliseconds() > 2 ? 1 : 0);
        const double t = (milliseconds()-start)/1000;
        if (t > seconds) return 0;
        const long x = std::lround(path(t, 0)), y = std::lround(path(t, 1));
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dx = x-sentX;
        input.mi.dy = y-sentY;
        input.mi.dwFlags = MOUSEEVENTF_MOVE;
        if ((input.mi.dx || input.mi.dy) && SendInput(1, &input, sizeof input) != 1) return 1;
        sentX = x, sentY = y;
    }
}

static void another(double start, double seconds) {
    char program[MAX_PATH], line[MAX_PATH+64];
    GetModuleFileNameA(nullptr, program, sizeof program);
    snprintf(line, sizeof line, "\"%s\" hand %.3f %.3f", program, start, seconds);
    STARTUPINFOA si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(program, line, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) fail("Cannot start the hand");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

void Hand::begin(HWND window, Way by, double seconds) {
    way = by;
    if (way != Poll) {
        RAWINPUTDEVICE d{1, 2, RIDEV_INPUTSINK, window};
        if (!RegisterRawInputDevices(&d, 1, sizeof d)) fail("Cannot read raw input");
    }
    // Wine gives raw input only while some window is in front. One that is never shown does not take the Mac's focus.
    HWND front = CreateWindowExA(WS_EX_TOOLWINDOW, "STATIC", "", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
    SetForegroundWindow(front);
    printf("In front: %s\n", GetForegroundWindow() == front ? "yes" : "no");
    int speed[3]{}; // no acceleration, so that counts arrive as they were sent
    SystemParametersInfoA(SPI_SETMOUSE, 0, speed, 0);
    SetCursorPos(GetSystemMetrics(SM_CXSCREEN)/2, GetSystemMetrics(SM_CYSCREEN)/2);
    GetCursorPos(&first);
    start = milliseconds() + 1500;
    if (way == Other) another(start, seconds);
    else std::thread([start = start, seconds] { drive(start, seconds); }).detach();
    log = fopen("mouse.csv", "w");
    if (!log) fail("Cannot write mouse.csv");
    fprintf(log, "frame,time,x,y,yaw,pitch,start\n");
}

void Hand::input(LPARAM handle) {
    RAWINPUT data;
    UINT size = sizeof data;
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(handle), RID_INPUT, &data, &size, sizeof(RAWINPUTHEADER)) == UINT(-1)) return;
    if (data.header.dwType != RIM_TYPEMOUSE || data.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) return;
    x += data.data.mouse.lLastX;
    y += data.data.mouse.lLastY;
}

void Hand::apply(Moment &m, int frame) {
    if (way == None) return;
    if (way == Poll) {
        POINT p;
        GetCursorPos(&p);
        x = p.x-first.x, y = p.y-first.y;
    }
    const float yaw = float(2.2-gain*x), pitch = clamp(float(-.2-gain*y), -.7f, .5f);
    const V3 ahead{std::sin(yaw)*std::cos(pitch), std::sin(pitch), std::cos(yaw)*std::cos(pitch)}, side{std::cos(yaw), 0, -std::sin(yaw)};
    m.eye = m.dolls[0].position + V3{0,1.55f,0} - ahead*4.1f + side*.5f;
    m.target = m.eye + ahead;
    m.focus = 4.1f;
    fprintf(log, "%d,%.3f,%ld,%ld,%.6f,%.6f,%.3f\n", frame, milliseconds(), x, y, yaw, pitch, start);
}
