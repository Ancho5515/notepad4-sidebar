#include "win32_backend.h"

#include <cstdlib>
#include <filesystem>
#include <iostream>

using namespace sidebar;

namespace {
constexpr UINT eventMessage = WM_APP + 1;

struct Hosts {
    std::vector<HANDLE> handles;
    ~Hosts() {
        for (const auto handle : handles) {
            if (WaitForSingleObject(handle, 0) == WAIT_TIMEOUT) TerminateProcess(handle, 2);
            CloseHandle(handle);
        }
    }
    bool start(const std::wstring& exe, const wchar_t* title) {
        std::wstring command = L"\"" + exe + L"\" " + title;
        STARTUPINFOW info{};
        info.cb = sizeof(info);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                            &info, &process)) return false;
        CloseHandle(process.hThread);
        handles.push_back(process.hProcess);
        return true;
    }
};

template<class Predicate> bool until(Predicate check, DWORD milliseconds = 2200) {
    const auto end = GetTickCount64() + milliseconds;
    do {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        if (check()) return true;
        Sleep(15);
    } while (GetTickCount64() < end);
    return false;
}

bool check(bool b, const char* scenario) {
    std::cout << (b ? "PASS " : "FAIL ") << scenario << '\n';
    return b;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 2;
    const auto host = std::filesystem::path(argv[1]).make_preferred().native();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HWND observerWindow = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                                 nullptr, nullptr, nullptr);
    WinEventObserver events;
    if (!check(observerWindow && events.start(observerWindow, eventMessage), "out-of-context events installed")) return 1;
    Hosts hosts;
    if (!hosts.start(host, L"Fixture A") || !hosts.start(host, L"Fixture B")) return 2;
    Win32Backend backend(L"SidebarFixture");
    std::vector<Snapshot> items;
    const auto scan = [&] { items = backend.discover(host).windows; return items.size() == 2; };
    if (!check(until(scan), "exact path identifies two real fixtures, not child controls")) return 1;
    if (!check(backend.discover(host + L".wrong").windows.empty(), "a different path is ignored")) return 1;
    const auto a = items[0], b = items[1];
    const Rect rect{220, 160, 920, 680};
    bool ok = check(backend.move(a.id, rect) && until([&] {
        const auto state = backend.observe(a.id);
        return state && sameFrame(state->visible, rect);
    }), "asynchronous positioning reaches requested DWM frame");

    auto wrong = a.id;
    ++wrong.started;
    ok &= check(!backend.move(wrong, {10, 10, 500, 500}) && !backend.close(wrong) && IsWindow(a.id.hwnd),
                "a reused process identity cannot position or close the window");

    PostMessageW(a.id.hwnd, WM_SYSCOMMAND, SC_MAXIMIZE, 0);
    ok &= check(until([&] { return IsZoomed(a.id.hwnd) != FALSE; }) && backend.normalize(a.id) &&
                until([&] { return IsZoomed(a.id.hwnd) == FALSE; }), "native maximize can be reverted without native hooks");

    PostMessageW(a.id.hwnd, WM_APP + 10, 0, 0);
    HWND popup{};
    ok &= check(until([&] { popup = backend.popup(a.id); return popup && !IsWindowEnabled(a.id.hwnd); }) &&
                !backend.move(a.id, rect) && !backend.close(a.id) && backend.rootOwner(popup) == a.id.hwnd,
                "owned dialog blocks geometry and close; foreground resolves to its owner");
    if (popup) PostMessageW(popup, WM_CLOSE, 0, 0);
    ok &= check(until([&] { return IsWindowEnabled(a.id.hwnd) != FALSE; }), "native dismissal leaves owner accessible");

    PostMessageW(a.id.hwnd, WM_APP + 12, 0, 0);
    int created = 0, destroyed = 0;
    ok &= check(until([&] {
        for (const auto& e : events.take()) {
            if (e.thread == a.id.thread) {
                created += e.type == EVENT_OBJECT_CREATE;
                destroyed += e.type == EVENT_OBJECT_DESTROY;
            }
        }
        return created >= 20 && destroyed >= 20 && backend.title(a.id) == L"Fixture title changed";
    }), "rapid create/destroy and title change arrive on the control queue");

    PostMessageW(a.id.hwnd, WM_APP + 11, 0, 0);
    Sleep(120);
    const auto start = GetTickCount64();
    backend.move(a.id, rect);
    const Rect other{240, 180, 950, 700};
    ok &= check(backend.move(b.id, other) && GetTickCount64() - start < 500 && until([&] {
        const auto state = backend.observe(b.id);
        return state && sameFrame(state->visible, other);
    }), "blocked message pump does not delay another window");

    ok &= check(backend.restore(b) && until([&] {
        const auto state = backend.observe(b.id);
        return state && sameFrame(state->outer, b.state.outer);
    }), "release restores original geometry without closing the window");
    ok &= check(backend.close(b.id) && until([&] { return !IsWindow(b.id.hwnd); }) && !backend.move(b.id, rect),
                "normal close destroys fixture and stale operations are refused");
    PostMessageW(a.id.hwnd, WM_CLOSE, 0, 0);
    ok &= check(until([&] { return !IsWindow(a.id.hwnd); }, 7500), "busy fixture remains open until it handles normal close");
    return ok ? 0 : 1;
}
