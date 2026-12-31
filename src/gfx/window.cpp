// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "gfx/window.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <timeapi.h>
#include <xinput.h>

namespace alchemy::gfx {
namespace {
constexpr wchar_t kClass[] = L"DQ8NativeRecomp";
// Bits del mando de PS2.
enum Pad : std::uint16_t { kSelect = 1, kL3 = 2, kR3 = 4, kStart = 8, kUp = 16, kRight = 32, kDown = 64, kLeft = 128, kL2 = 256, kR2 = 512, kL1 = 1024, kR1 = 2048, kTriangle = 4096, kCircle = 8192, kCross = 16384, kSquare = 32768 };

// Teclado: 16 botones y cuatro direcciones de la palanca izquierda.
struct Key { int vk; std::uint32_t bit; };
constexpr std::uint32_t kStickUp = 1u << 16, kStickDown = 1u << 17, kStickLeft = 1u << 18, kStickRight = 1u << 19;
constexpr std::uint32_t kLookLeft = 1u << 20, kLookRight = 1u << 21, kLookUp = 1u << 22, kLookDown = 1u << 23;
constexpr Key kKeys[] = {{VK_UP, kUp}, {VK_DOWN, kDown}, {VK_LEFT, kLeft}, {VK_RIGHT, kRight}, {'K', kCross}, {'L', kCircle}, {'I', kTriangle}, {'J', kSquare},
                         {VK_RETURN, kStart}, {VK_BACK, kSelect}, {'Q', kL1}, {'E', kR1}, {'1', kL2}, {'3', kR2}, {'W', kStickUp}, {'S', kStickDown}, {'A', kStickLeft}, {'D', kStickRight},
                         {'F', kLookLeft}, {'H', kLookRight}, {'T', kLookUp}, {'G', kLookDown}};
constexpr Key kButtons[] = {{XINPUT_GAMEPAD_DPAD_UP, kUp}, {XINPUT_GAMEPAD_DPAD_DOWN, kDown}, {XINPUT_GAMEPAD_DPAD_LEFT, kLeft}, {XINPUT_GAMEPAD_DPAD_RIGHT, kRight},
                            {XINPUT_GAMEPAD_START, kStart}, {XINPUT_GAMEPAD_BACK, kSelect}, {XINPUT_GAMEPAD_LEFT_THUMB, kL3}, {XINPUT_GAMEPAD_RIGHT_THUMB, kR3},
                            {XINPUT_GAMEPAD_LEFT_SHOULDER, kL1}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, kR1}, {XINPUT_GAMEPAD_A, kCross}, {XINPUT_GAMEPAD_B, kCircle}, {XINPUT_GAMEPAD_X, kSquare}, {XINPUT_GAMEPAD_Y, kTriangle}};

LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams));
    if (auto *self = reinterpret_cast<Window *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)); self && self->handle()) return self->message(message, w, l);
    return DefWindowProcW(hwnd, message, w, l);
}

// XInput sale del sistema: sin él, solo hay teclado.
using GetState = DWORD(WINAPI *)(DWORD, XINPUT_STATE *);
GetState xinput() {
    static const GetState f = [] {
        for (const wchar_t *name : {L"xinput1_4.dll", L"xinput9_1_0.dll"})
            if (HMODULE m = LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
                if (auto p = GetProcAddress(m, "XInputGetState")) return reinterpret_cast<GetState>(reinterpret_cast<void *>(p));
        return GetState{};
    }();
    return f;
}
std::uint8_t axis(int value) {  // zona muerta del 24 %, 128 en el centro
    constexpr int dead = 7849;
    if (std::abs(value) <= dead) return 128;
    const int v = value > 0 ? (value - dead) * 127 / (32767 - dead) : (value + dead) * 128 / (32768 - dead);
    return static_cast<std::uint8_t>(std::clamp(128 + v, 0, 255));
}
}

Window::~Window() {
    if (hwnd_) restore_monitor(), timeEndPeriod(1), DestroyWindow(static_cast<HWND>(std::exchange(hwnd_, nullptr)));
}

bool Window::open(const std::string &title, std::uint32_t width, std::uint32_t height, bool fullscreen, std::string &error) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);  // la escala la decide ZoomScaler, no Windows
    WNDCLASSEXW c{};
    c.cbSize = sizeof c;
    c.lpfnWndProc = procedure, c.hInstance = GetModuleHandleW(nullptr), c.lpszClassName = kClass;
    c.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    c.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    // El icono del ejecutable, si lo lleva: el mismo en la ventana, en la barra de tareas y al cambiar de tarea.
    const auto icon = [&](int w, int h) { return static_cast<HICON>(LoadImageW(c.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(w), GetSystemMetrics(h), LR_SHARED)); };
    c.hIcon = icon(SM_CXICON, SM_CYICON), c.hIconSm = icon(SM_CXSMICON, SM_CYSMICON);
    RegisterClassExW(&c);  // repetirla no es un error
    RECT r{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForSystem());
    std::wstring wide(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, title.c_str(), -1, nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, title.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
    HWND hwnd = CreateWindowExW(0, kClass, wide.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, c.hInstance, this);
    if (!hwnd) return error = "CreateWindowEx, error " + std::to_string(GetLastError()), false;
    hwnd_ = hwnd;
    timeBeginPeriod(1);  // las esperas del hilo de render se piden en milisegundos
    RECT client;
    GetClientRect(hwnd, &client);
    size_ = static_cast<std::uint64_t>(client.right) << 32 | static_cast<std::uint32_t>(client.bottom);
    ShowWindow(hwnd, SW_SHOW);
    if (fullscreen) toggle_fullscreen();
    return true;
}

void Window::toggle_fullscreen() { set_mode(mode_ == Mode::windowed ? Mode::borderless : Mode::windowed, 0, 0); }

void Window::restore_monitor() {
    if (!changed_monitor_.empty()) ChangeDisplaySettingsExW(changed_monitor_.c_str(), nullptr, nullptr, 0, nullptr), changed_monitor_.clear();
}

bool Window::set_mode(Mode mode, std::uint32_t width, std::uint32_t height) {
    HWND hwnd = static_cast<HWND>(hwnd_);
    if (mode_ == Mode::windowed && mode != Mode::windowed) {
        RECT r;
        GetWindowRect(hwnd, &r);
        style_ = GetWindowLongW(hwnd, GWL_STYLE), left_ = r.left, top_ = r.top, right_ = r.right, bottom_ = r.bottom;
    }
    restore_monitor();
    bool done = true;
    if (mode == Mode::windowed) {
        if (mode_ != Mode::windowed) {
            SetWindowLongW(hwnd, GWL_STYLE, style_);
            SetWindowPos(hwnd, HWND_NOTOPMOST, left_, top_, right_ - left_, bottom_ - top_, SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
        }
        if (width && height) {
            if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
            RECT r{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
            AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(hwnd));
            MONITORINFO m{};
            m.cbSize = sizeof m;
            GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &m);
            const LONG w = r.right - r.left, h = r.bottom - r.top;  // centrada, y con el título siempre a mano
            const LONG x = std::max(m.rcWork.left, (m.rcWork.left + m.rcWork.right - w) / 2), y = std::max(m.rcWork.top, (m.rcWork.top + m.rcWork.bottom - h) / 2);
            SetWindowPos(hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOOWNERZORDER);
        }
    } else {
        MONITORINFOEXW m{};
        m.cbSize = sizeof m;
        const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        GetMonitorInfoW(monitor, &m);
        if (mode == Mode::fullscreen && width && height) {
            DEVMODEW d{};
            d.dmSize = sizeof d, d.dmPelsWidth = width, d.dmPelsHeight = height, d.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
            if (ChangeDisplaySettingsExW(m.szDevice, &d, nullptr, CDS_FULLSCREEN, nullptr) == DISP_CHANGE_SUCCESSFUL) changed_monitor_ = m.szDevice;
            else done = false;  // el monitor no la admite: queda la del escritorio
            GetMonitorInfoW(monitor, &m);
        }
        SetWindowLongW(hwnd, GWL_STYLE, (style_ & ~WS_OVERLAPPEDWINDOW) | static_cast<long>(WS_POPUP));
        SetWindowPos(hwnd, HWND_TOP, m.rcMonitor.left, m.rcMonitor.top, m.rcMonitor.right - m.rcMonitor.left, m.rcMonitor.bottom - m.rcMonitor.top, SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    }
    mode_ = mode;
    return done;
}

bool Window::minimized() const { return IsIconic(static_cast<HWND>(hwnd_)); }

void Window::set_title(const std::string &title) {
    std::wstring wide(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, title.c_str(), -1, nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, title.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
    SetWindowTextW(static_cast<HWND>(hwnd_), wide.c_str());
}

std::vector<Input> Window::take_input() { return std::exchange(input_, {}); }

std::intptr_t Window::message(unsigned message, std::uintptr_t w, std::intptr_t l) {
    HWND hwnd = static_cast<HWND>(hwnd_);
    const auto mouse = [&](Input::Kind kind, int code) { if (listening_) input_.push_back({kind, code, false, static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))}); };
    switch (message) {
    case WM_GETMINMAXINFO:  // una ventana de 4K cabe aunque el monitor sea menor
        reinterpret_cast<MINMAXINFO *>(l)->ptMaxTrackSize = {16384, 16384};
        reinterpret_cast<MINMAXINFO *>(l)->ptMinTrackSize = {480, 360};
        return 0;
    case WM_MOUSEMOVE: mouse(Input::Kind::move, 0); return 0;
    case WM_LBUTTONDOWN: mouse(Input::Kind::click, 0); return 0;
    case WM_RBUTTONDOWN: mouse(Input::Kind::click, 1); return 0;
    case WM_MOUSEWHEEL: mouse(Input::Kind::wheel, GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA); return 0;
    case WM_CHAR: if (listening_) input_.push_back({Input::Kind::character, static_cast<int>(w)}); return 0;
    case WM_CLOSE: close_ = true; return 0;
    case WM_SIZE: size_ = static_cast<std::uint64_t>(LOWORD(l)) << 32 | HIWORD(l); return 0;
    case WM_SETFOCUS: focused_ = true; return 0;
    case WM_KILLFOCUS: focused_ = false, keys_ = 0; return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SYSCHAR: return 0;  // sin pitido con Alt+Intro
    case WM_SYSKEYUP:  // soltar una tecla con Alt pulsado: si no, seguiría apretada
        for (const Key &k : kKeys)
            if (static_cast<std::uintptr_t>(k.vk) == w) keys_ &= ~k.bit;
        break;
    case WM_SYSKEYDOWN:
        if (w == VK_RETURN && !(l & (1 << 30))) return toggle_fullscreen(), 0;
        break;
    case WM_KEYDOWN: case WM_KEYUP:
        if (message == WM_KEYDOWN && w == VK_F11 && !(l & (1 << 30))) return toggle_fullscreen(), 0;
        if (message == WM_KEYDOWN && input_.size() < 256 && (listening_ || w == VK_ESCAPE)) input_.push_back({Input::Kind::key, static_cast<int>(w), (l & (1 << 30)) != 0});
        for (const Key &k : kKeys)
            if (static_cast<std::uintptr_t>(k.vk) == w) message == WM_KEYDOWN ? keys_ |= k.bit : keys_ &= ~k.bit;
        return 0;
    default: break;
    }
    return DefWindowProcW(hwnd, message, w, l);
}

void Window::pump(const std::function<bool()> &finished) {
    while (!finished()) poll(15);
}

void Window::poll(unsigned wait_ms) {
    if (wait_ms) MsgWaitForMultipleObjectsEx(0, nullptr, wait_ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) TranslateMessage(&m), DispatchMessageW(&m);
}

void Window::vibrate(std::uint16_t motors) const {
    using SetState = DWORD(WINAPI *)(DWORD, XINPUT_VIBRATION *);
    static const SetState set = [] {
        for (const wchar_t *name : {L"xinput1_4.dll", L"xinput9_1_0.dll"})
            if (HMODULE m = LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
                if (auto p = GetProcAddress(m, "XInputSetState")) return reinterpret_cast<SetState>(reinterpret_cast<void *>(p));
        return SetState{};
    }();
    XINPUT_VIBRATION v{static_cast<WORD>((motors >> 8) * 257), static_cast<WORD>((motors & 0xFF) ? 0xFFFF : 0)};  // el pequeño de PS2 solo se enciende o se apaga
    if (set) set(0, &v);
}

PadBrand Window::connected_pad() {
    UINT n = 0;
    GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST));
    std::vector<RAWINPUTDEVICELIST> list(n);
    n = n ? GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST)) : 0;
    PadBrand found = PadBrand::none;
    for (UINT i = 0; i < n && n != UINT(-1); ++i) {
        RID_DEVICE_INFO info{};
        UINT size = info.cbSize = sizeof info;
        if (list[i].dwType != RIM_TYPEHID || GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &size) == UINT(-1)) continue;
        if (info.hid.usUsagePage != 1 || (info.hid.usUsage != 4 && info.hid.usUsage != 5)) continue;  // palanca o mando
        if (info.hid.dwVendorId == 0x054C) return PadBrand::playstation;
        if (info.hid.dwVendorId == 0x057E) return PadBrand::nintendo;
        found = PadBrand::xbox;
    }
    XINPUT_STATE s{};
    if (found == PadBrand::none && xinput() && xinput()(0, &s) == ERROR_SUCCESS) return PadBrand::xbox;
    return found;
}

PadState Window::pad(bool keyboard) const {
    PadState p;
    const std::uint32_t k = keyboard ? keys_.load() : 0;
    p.buttons = static_cast<std::uint16_t>(k);
    if (k & kStickUp) p.left_y = 0;
    if (k & kStickDown) p.left_y = 255;
    if (k & kStickLeft) p.left_x = 0;
    if (k & kStickRight) p.left_x = 255;
    if (k & kLookLeft) p.right_x = 0;
    if (k & kLookRight) p.right_x = 255;
    if (k & kLookUp) p.right_y = 0;
    if (k & kLookDown) p.right_y = 255;
    XINPUT_STATE s{};
    // Un mando ausente cuesta milisegundos en cada consulta: se vuelve a buscar cada dos segundos.
    static thread_local ULONGLONG retry = 0;
    const ULONGLONG now = GetTickCount64();
    if (!focused_ || !xinput() || now < retry) return p;
    if (xinput()(0, &s) != ERROR_SUCCESS) return retry = now + 2000, p;
    for (const Key &b : kButtons)
        if (s.Gamepad.wButtons & b.vk) p.buttons |= static_cast<std::uint16_t>(b.bit);
    if (s.Gamepad.bLeftTrigger > 60) p.buttons |= kL2;
    if (s.Gamepad.bRightTrigger > 60) p.buttons |= kR2;
    const auto use = [](std::uint8_t &to, std::uint8_t v) { if (v != 128) to = v; };
    use(p.left_x, axis(s.Gamepad.sThumbLX)), use(p.left_y, axis(-1 - s.Gamepad.sThumbLY));
    use(p.right_x, axis(s.Gamepad.sThumbRX)), use(p.right_y, axis(-1 - s.Gamepad.sThumbRY));
    return p;
}

}
#endif
