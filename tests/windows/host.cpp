#include <windows.h>

constexpr wchar_t className[] = L"SidebarFixture";

LRESULT CALLBACK HostProc(HWND window, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_CREATE:
        CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"Fixture", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                        12, 12, 220, 30, window, nullptr, nullptr, nullptr);
        return 0;
    case WM_APP + 10: {
        // The real dialog loop keeps receiving messages while its owner is disabled.
        MessageBoxW(window, L"This dialog belongs to the fixture.", L"Fixture dialog", MB_OK);
        return 0;
    }
    case WM_APP + 11:
        Sleep(6500);
        return 0;
    case WM_APP + 12:
        for (int i = 0; i != 20; ++i) {
            const HWND transient = CreateWindowExW(0, L"STATIC", L"Transient", WS_POPUP | WS_VISIBLE,
                                                   40, 40, 160, 80, nullptr, nullptr, nullptr, nullptr);
            DestroyWindow(transient);
        }
        SetWindowTextW(window, L"Fixture title changed");
        return 0;
    case WM_APP + 13:
        return AllowSetForegroundWindow(static_cast<DWORD>(w));
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, msg, w, l);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const WNDCLASSW wc{0, HostProc, 0, 0, instance, nullptr, LoadCursorW(nullptr, IDC_ARROW),
                       GetSysColorBrush(COLOR_WINDOW), nullptr, className};
    RegisterClassW(&wc);
    const HWND window = CreateWindowExW(0, className, *args ? args : L"Fixture", WS_OVERLAPPEDWINDOW,
                                       120, 140, 640, 440, nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    ShowWindow(window, SW_SHOWNORMAL);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
    return static_cast<int>(msg.wParam);
}
