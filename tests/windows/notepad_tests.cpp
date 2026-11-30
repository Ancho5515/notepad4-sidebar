#include "desktop_checks.h"
#include "clip.h"
#include "preview.h"
#include "theme.h"

#include <commdlg.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <ole2.h>
#include <oleacc.h>
#include <psapi.h>
#include <richedit.h>
#include <richole.h>
#include <shellapi.h>
#include <tom.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;
using namespace sidebar;

namespace {
constexpr auto sideClass = L"Notepad4Sidebar.Window";
constexpr int maxButton = 101, minButton = 102, listControl = 104, closeButton = 105;
constexpr int markdownControl = 115;

std::wstring controlText(HWND child, std::size_t capacity = 4096) {
    std::wstring text(capacity, L'\0');
    DWORD_PTR copied{};
    if (!child || !SendMessageTimeoutW(child, WM_GETTEXT, text.size(), reinterpret_cast<LPARAM>(text.data()),
                                      SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, 160, &copied) ||
        copied >= text.size()) return {};
    text.resize(copied);
    return text;
}

void require(bool result, const char* scenario) {
    if (!result) throw std::runtime_error(scenario);
}

template<class Predicate> bool until(Predicate check, DWORD timeout = 2200) {
    const auto end = GetTickCount64() + timeout;
    do {
        if (check()) return true;
        Sleep(10);
    } while (GetTickCount64() < end);
    return false;
}

void passed(const char* scenario) { std::cout << "PASS " << scenario << std::endl; }

std::string utf8(std::wstring_view s) {
    if (s.empty()) return {};
    const auto bytes = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string text(static_cast<std::size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), text.data(), bytes, nullptr, nullptr);
    return text;
}

struct Process {
    HANDLE handle{};
    DWORD id{};
    bool editor{};
};

class Fixtures {
public:
    ~Fixtures() {
        for (const auto& child : children_ | std::views::reverse) {
            if (WaitForSingleObject(child.handle, 0) == WAIT_TIMEOUT) {
                EnumWindows([](HWND window, LPARAM context) -> BOOL {
                    const auto& process = *reinterpret_cast<const Process*>(context);
                    DWORD id{};
                    GetWindowThreadProcessId(window, &id);
                    if (id == process.id && !GetWindow(window, GW_OWNER)) PostMessageW(window, WM_CLOSE, 0, 0);
                    return TRUE;
                }, reinterpret_cast<LPARAM>(&child));
                // Only fixtures may need cleanup. In particular, never terminate Notepad4.
                if (!child.editor && WaitForSingleObject(child.handle, 1400) == WAIT_TIMEOUT)
                    TerminateProcess(child.handle, 1);
            }
            CloseHandle(child.handle);
        }
    }

    Process start(const fs::path& image, const std::wstring& args, bool editor = false) {
        std::wstring cmd = L"\"" + image.native() + L"\" " + args;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info{};
        require(CreateProcessW(image.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                               image.parent_path().c_str(), &startup, &info) != FALSE, "launch dedicated process");
        CloseHandle(info.hThread);
        children_.push_back({info.hProcess, info.dwProcessId, editor});
        return children_.back();
    }

    HANDLE process(DWORD id) const {
        const auto found = std::ranges::find(children_, id, &Process::id);
        return found == children_.end() ? nullptr : found->handle;
    }

private:
    std::vector<Process> children_;
};

fs::path stage(const fs::path& source, const fs::path& folder, const wchar_t* file) {
    fs::create_directories(folder);
    const auto target = folder / file;
    fs::copy_file(source, target);
    return target;
}

std::wstring quote(const fs::path& path) { return L"\"" + path.native() + L"\""; }

fs::path document(const fs::path& directory, const wchar_t* name, std::string_view initial) {
    fs::create_directories(directory);
    const auto path = directory / name;
    std::ofstream file(path, std::ios::binary);
    file << initial;
    require(static_cast<bool>(file), "write dedicated fixture document");
    return path;
}

bool fileContains(const fs::path& path, std::string_view text) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {}).find(text) != std::string::npos;
}

Snapshot awaitEditor(const Win32Backend& backend, const fs::path& path, DWORD pid) {
    Snapshot window;
    require(until([&] {
        for (const auto& item : backend.discover(path.native()).windows) {
            if (item.id.pid == pid && backend.title(item.id).find(L" - Notepad4") != std::wstring::npos) {
                window = item;
                return true;
            }
        }
        return false;
    }, 4500), "find test Notepad4 window by process, image and class");
    return window;
}

HWND awaitWindow(const wchar_t* cls, DWORD expected) {
    HWND window{};
    require(until([&] {
        window = FindWindowW(cls, nullptr);
        DWORD pid{};
        GetWindowThreadProcessId(window, &pid);
        return expected == pid;
    }), "find dedicated sidebar/test host");
    return window;
}

Rect frame(HWND window) {
    RECT result{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &result, sizeof(result))))
        GetWindowRect(window, &result);
    return fromWin(result);
}

POINT center(Rect r) { return {r.left + r.width() / 2, r.top + r.height() / 2}; }

Rect bounds(HWND window) {
    RECT rect{};
    return window && GetWindowRect(window, &rect) ? fromWin(rect) : Rect{};
}

void showRect(const char* label, Rect r) {
    std::cout << label << ' ' << r.left << ',' << r.top << ',' << r.right << ',' << r.bottom << std::endl;
}

INPUT absolutePointerMove(POINT point) {
    INPUT move{};
    move.type = INPUT_MOUSE;
    move.mi.dx = MulDiv(point.x - GetSystemMetrics(SM_XVIRTUALSCREEN), 65535, GetSystemMetrics(SM_CXVIRTUALSCREEN) - 1);
    move.mi.dy = MulDiv(point.y - GetSystemMetrics(SM_YVIRTUALSCREEN), 65535, GetSystemMetrics(SM_CYVIRTUALSCREEN) - 1);
    move.mi.dwFlags = MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK | MOUSEEVENTF_MOVE;
    return move;
}

bool movePointer(POINT point) {
    auto move = absolutePointerMove(point);
    return SendInput(1, &move, sizeof(move)) == 1 && until([&] {
        POINT cursor{};
        return GetCursorPos(&cursor) &&
               std::abs(cursor.x - point.x) < 3 && std::abs(cursor.y - point.y) < 3;
    }, 250);
}

bool mouseButton(DWORD flag) {
    INPUT buttonInput{};
    buttonInput.type = INPUT_MOUSE;
    buttonInput.mi.dwFlags = flag;
    return SendInput(1, &buttonInput, sizeof(buttonInput)) == 1;
}

bool click(HWND target, POINT point, unsigned count = 1) {
    if (!IsWindowVisible(target) || WindowFromPoint(point) != target || !movePointer(point)) return false;
    POINT cursor{};
    if (!GetCursorPos(&cursor) || WindowFromPoint(cursor) != target) return false;
    for (unsigned i = 0; i < 2 * count; ++i) {
        if (!mouseButton(i % 2 ? MOUSEEVENTF_LEFTUP : MOUSEEVENTF_LEFTDOWN)) return false;
        Sleep(18);
    }
    return true;
}

bool clickLink(HWND target, POINT point, bool right, bool ctrl) {
    if (WindowFromPoint(point) != target || !movePointer(point)) return false;
    INPUT control{};
    control.type = INPUT_KEYBOARD;
    control.ki.wVk = VK_CONTROL;
    if (ctrl && SendInput(1, &control, sizeof(control)) != 1) return false;
    const bool down = mouseButton(right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN);
    const bool up = mouseButton(right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP);
    control.ki.dwFlags = KEYEVENTF_KEYUP;
    const bool released = !ctrl || SendInput(1, &control, sizeof(control)) == 1;
    return down && up && released;
}

bool drag(HWND target, POINT start, POINT end) {
    if (GetAncestor(WindowFromPoint(start), GA_ROOT) != target || !movePointer(start) ||
        !mouseButton(MOUSEEVENTF_LEFTDOWN)) return false;
    Sleep(60);
    for (int i = 1; i <= 8; ++i) {
        movePointer({start.x + (end.x - start.x) * i / 8, start.y + (end.y - start.y) * i / 8});
        Sleep(30);
    }
    const bool reached = movePointer(end);
    return mouseButton(MOUSEEVENTF_LEFTUP) && reached;
}

bool button(HWND sidebar, int id) {
    const auto hwnd = GetDlgItem(sidebar, id);
    RECT rect{};
    const auto target = [&] {
        auto point = center(fromWin(rect));
        if (id == markdownControl) point.x = rect.left + pixels(7, GetDpiForWindow(hwnd));
        return point;
    };
    if (!hwnd || !until([&] {
        return IsWindowEnabled(hwnd) && IsWindowVisible(hwnd) && GetWindowRect(hwnd, &rect) &&
               WindowFromPoint(target()) == hwnd;
    }, 650)) {
        wchar_t hit[128]{}, foreground[128]{};
        GetClassNameW(WindowFromPoint(center(fromWin(rect))), hit, static_cast<int>(std::size(hit)));
        GetClassNameW(GetForegroundWindow(), foreground, static_cast<int>(std::size(foreground)));
        std::wcerr << L"Button " << id << L" blocked, hit=" << hit << L" foreground=" << foreground << L"\n";
        return false;
    }
    return click(hwnd, target());
}

LRESULT listQuery(HWND list, UINT message, WPARAM index = 0, LPARAM value = 0) {
    DWORD_PTR result{};
    require(SendMessageTimeoutW(list, message, index, value, SMTO_ABORTIFHUNG | SMTO_BLOCK, 300, &result) != 0,
            "sidebar list responds");
    return static_cast<LRESULT>(result);
}

struct Row { LONG index; std::wstring title; POINT point; HWND button{}; };

Rect listArea(HWND list) {
    RECT client{};
    GetClientRect(list, &client);
    POINT origin{};
    ClientToScreen(list, &origin);
    return translated(fromWin(client), origin.x, origin.y);
}

int tabCount(HWND list) {
    int count = 0;
    for (auto button = GetWindow(list, GW_CHILD); button; button = GetWindow(button, GW_HWNDNEXT)) ++count;
    return count;
}

bool tabSelected(HWND button) { return (GetWindowLongPtrW(button, GWL_STYLE) & WS_TABSTOP) != 0; }

std::vector<Row> rows(HWND list) {
    if (GetDlgCtrlID(list) == listControl) {
        std::vector<Row> result;
        const auto area = listArea(list);
        for (auto button = GetWindow(list, GW_CHILD); button; button = GetWindow(button, GW_HWNDNEXT)) {
            const auto rect = bounds(button);
            const auto visible = Rect{rect.left, std::max(rect.top, area.top), rect.right, std::min(rect.bottom, area.bottom)};
            result.push_back({GetDlgCtrlID(button) - 1, controlText(button), center(visible.height() > 0 ? visible : rect), button});
        }
        std::ranges::sort(result, {}, &Row::index);
        return result;
    }
    IAccessible* control{};
    if (FAILED(AccessibleObjectFromWindow(list, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
                                          reinterpret_cast<void**>(&control)))) return {};
    std::vector<Row> result;
    LONG count{};
    if (SUCCEEDED(control->get_accChildCount(&count))) {
        for (LONG i = 1; i <= count; ++i) {
            VARIANT child{};
            child.vt = VT_I4;
            child.lVal = i;
            BSTR name{};
            LONG x{}, y{}, w{}, h{};
            if (SUCCEEDED(control->get_accName(child, &name)) && name &&
                SUCCEEDED(control->accLocation(&x, &y, &w, &h, child))) {
                result.push_back({i - 1, name, {x + w / 2, y + h / 2}});
            }
            SysFreeString(name);
        }
    }
    control->Release();
    return result;
}

Row findRow(HWND list, std::wstring_view prefix) {
    Row match{};
    if (until([&] {
        for (const auto& row : rows(list)) {
            if (row.title.find(prefix) != std::wstring::npos) {
                match = row;
                return true;
            }
        }
        return false;
    }, 1200)) return match;
    throw std::runtime_error("find document row by accessible name: " + utf8(prefix));
}

bool key(HWND expected, WORD vk, WORD modifier = 0) {
    if (GetForegroundWindow() != expected) return false;
    INPUT input[4]{};
    UINT count = 0;
    const auto append = [&](WORD code, bool up) {
        auto& event = input[count++];
        event.type = INPUT_KEYBOARD;
        event.ki.wVk = code;
        event.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    };
    if (modifier) append(modifier, false);
    append(vk, false);
    append(vk, true);
    if (modifier) append(modifier, true);
    return SendInput(count, input, sizeof(INPUT)) == count;
}

bool editorFocused(const WindowId& id) {
    GUITHREADINFO state{};
    state.cbSize = sizeof(state);
    wchar_t cls[64]{};
    return GetForegroundWindow() == id.hwnd && GetGUIThreadInfo(id.thread, &state) &&
           GetAncestor(state.hwndFocus, GA_ROOT) == id.hwnd &&
           GetClassNameW(state.hwndFocus, cls, static_cast<int>(std::size(cls))) && std::wstring_view(cls) == L"Scintilla";
}

bool injectText(std::wstring_view text) {
    std::vector<INPUT> events;
    for (const wchar_t c : text) {
        for (const auto flags : {KEYEVENTF_UNICODE, KEYEVENTF_UNICODE | KEYEVENTF_KEYUP}) {
            INPUT event{};
            event.type = INPUT_KEYBOARD;
            event.ki.wScan = c;
            event.ki.dwFlags = flags;
            events.push_back(event);
        }
    }
    return SendInput(static_cast<UINT>(events.size()), events.data(), sizeof(INPUT)) == events.size();
}

bool type(const WindowId& id, std::wstring_view text) {
    return editorFocused(id) && injectText(text);
}

bool filenameEditFocused(HWND dialog) {
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    wchar_t cls[32]{};
    return GetForegroundWindow() == dialog && GetGUIThreadInfo(GetWindowThreadProcessId(dialog, nullptr), &info) &&
           GetAncestor(info.hwndFocus, GA_ROOT) == dialog &&
           GetClassNameW(info.hwndFocus, cls, static_cast<int>(std::size(cls))) && std::wstring_view(cls) == L"Edit";
}

std::wstring saveTo(const Win32Backend& backend, const WindowId& editor, HWND list, const fs::path& file,
                    std::string_view content, const char* scenario) {
    fs::create_directories(file.parent_path());
    const auto before = backend.title(editor);
    const auto rebar = FindWindowExW(editor.hwnd, nullptr, REBARCLASSNAMEW, nullptr);
    const auto toolbar = rebar ? FindWindowExW(rebar, nullptr, TOOLBARCLASSNAMEW, nullptr) : nullptr;
    require(toolbar != nullptr, "find Notepad4 toolbar");
    const auto toolbarButtons = rows(toolbar);
    const auto save = std::ranges::find_if(toolbarButtons, [](const Row& row) {
        return row.title.find(L"另存为") != std::wstring::npos || row.title.find(L"Save As") != std::wstring::npos;
    });
    require(save != toolbarButtons.end() && click(toolbar, save->point), "click native Save As toolbar button");
    HWND dialog{};
    require(until([&] { dialog = backend.popup(editor); return dialog && filenameEditFocused(dialog); }),
            "native Save As has an active filename field and is owned by the editor");
    require(tabCount(list) == 2, "Save As dialog does not add a tab");
    require(key(dialog, 'A', VK_CONTROL) && filenameEditFocused(dialog) && injectText(file.native()),
            "type the dedicated output path into the owned Save As dialog");
    const auto confirm = GetTickCount64();
    require(key(dialog, VK_RETURN), "confirm the isolated test Save As");
    std::wstring after;
    std::uint64_t changed = 0;
    require(until([&] {
        after = backend.title(editor);
        if (!changed && after != before) changed = GetTickCount64();
        if (IsWindow(dialog) || after == before || !fileContains(file, content) || tabCount(list) != 2) return false;
        const auto visible = rows(list);
        return std::ranges::find(visible, after, &Row::title) != visible.end() &&
               std::ranges::find(visible, before, &Row::title) == visible.end();
    }, 3500), "file is saved and the same sidebar row uses the new native caption");
    require(backend.matches(editor), "Save As keeps the same editor identity");
    const auto confirmed = GetTickCount64();
    std::cout << scenario << " confirm_to_tab_ms=" << confirmed - confirm
              << " native_title_to_tab_ms=" << confirmed - changed << std::endl;
    return after;
}

POINT captionPoint(HWND window, LRESULT hit) {
    RECT r{};
    GetWindowRect(window, &r);
    const auto dpi = GetDpiForWindow(window);
    RECT buttons{};
    require(SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CAPTION_BUTTON_BOUNDS, &buttons, sizeof(buttons))) &&
            buttons.right > buttons.left && buttons.bottom > buttons.top, "read DWM caption button area");
    const LONG y = r.top + (buttons.top + buttons.bottom) / 2;
    if (hit == HTMAXBUTTON) return {r.left + (buttons.left + buttons.right) / 2, y};
    return {r.left + pixels(100, dpi), y};
}

bool returnToEditor(const WindowId& editor) {
    if (editorFocused(editor)) return true;
    if (click(editor.hwnd, captionPoint(editor.hwnd, HTCAPTION)) && until([&] { return editorFocused(editor); }, 600)) return true;
    // The browser can cover the entire editor after opening the loopback page.
    const auto foreground = GetForegroundWindow();
    return foreground && key(foreground, VK_TAB, VK_MENU) && until([&] { return editorFocused(editor); }, 1800);
}

std::uint64_t processTime(HANDLE process) {
    FILETIME created{}, exited{}, kernel{}, user{};
    require(GetProcessTimes(process, &created, &exited, &kernel, &user) != FALSE, "process CPU time");
    const auto stamp = [](FILETIME t) { return (static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return stamp(kernel) + stamp(user);
}

std::size_t privateBytes(HANDLE process) {
    PROCESS_MEMORY_COUNTERS_EX data{};
    require(GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&data), sizeof(data)) != FALSE,
            "process private memory");
    return data.PrivateUsage;
}

void summarize(const char* label, std::vector<std::uint64_t> ms) {
    std::ranges::sort(ms);
    const auto rank = [&](std::size_t pct) { return ms[(ms.size() * pct + 99) / 100 - 1]; };
    std::cout << label << " n=" << ms.size() << " P50=" << rank(50) << "ms P95=" << rank(95)
              << "ms max=" << ms.back() << "ms" << std::endl;
}

void verifyTray(Fixtures& fixtures, const Win32Backend& backend, const fs::path& sidebar, const fs::path& editor,
                const fs::path& host, const fs::path& runDir) {
    const auto backdrop = awaitWindow(L"SidebarFixture", fixtures.start(host, L"Sidebar Startup Fixture").id);
    const auto focusBackdrop = [&] {
        if (GetForegroundWindow() == backdrop) return true;
        if (!SetWindowPos(backdrop, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)) return false;
        const bool focused = until([&] { return IsWindowVisible(backdrop) && click(backdrop, center(frame(backdrop))); }, 800) &&
            until([&] { return GetForegroundWindow() == backdrop; }, 500);
        SetWindowPos(backdrop, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return focused;
    };
    if (!focusBackdrop()) {
        std::cout << "Bring Sidebar Startup Fixture to the foreground." << std::endl;
        require(until([&] { return GetForegroundWindow() == backdrop; }, 20000), "startup fixture has foreground");
    }
    const auto child = fixtures.start(sidebar, L"--portable --diagnostics --editor " + quote(editor));
    const auto panel = awaitWindow(sideClass, child.id);
    const NOTIFYICONIDENTIFIER icon{sizeof(icon), panel, 1, {}};
    RECT trayRect{};
    require(until([&] { return SUCCEEDED(Shell_NotifyIconGetRect(&icon, &trayRect)); }), "Shell registers the notification area icon");
    require(!until([&] { return IsWindowVisible(panel) || GetForegroundWindow() != backdrop; }, 450),
            "standby launch keeps the sidebar hidden and the existing foreground untouched");
    const auto duplicate = fixtures.start(sidebar, L"--portable");
    require(WaitForSingleObject(duplicate.handle, 1800) == WAIT_OBJECT_0 && !IsWindowVisible(panel),
            "a second background launch remains silent");
    const auto file = document(runDir / L"docs", L"tray-editor.txt", "tray startup\r\n");
    const auto list = GetDlgItem(panel, listControl);
    require(list != nullptr, "sidebar document list is ready");
    const auto open = [&] {
        const auto app = awaitEditor(backend, editor, fixtures.start(editor, L"/n " + quote(file), true).id);
        if (GetForegroundWindow() == backdrop && listQuery(backdrop, WM_APP + 13, GetCurrentProcessId()))
            SetForegroundWindow(app.id.hwnd);
        require(until([&] { return editorFocused(app.id) && IsWindowVisible(panel) && tabCount(list) == 1; }, 4500),
                "resident sidebar discovers the Notepad4 document and shows without taking focus");
        return app;
    };
    const auto reveal = [&] {
        require(listQuery(backdrop, WM_APP + 13, child.id) != 0, "foreground fixture authorizes explicit sidebar activation");
        const auto request = fixtures.start(sidebar, L"--show");
        require(WaitForSingleObject(request.handle, 1800) == WAIT_OBJECT_0, "show command is forwarded to resident sidebar");
    };
    const auto app = open();
    require(button(panel, minButton) && until([&] { return IsIconic(app.id.hwnd) && !IsWindowVisible(panel); }),
            "a group with an open document can be minimized to the background");
    require(focusBackdrop(), "unrelated window receives focus before restore");
    reveal();
    require(until([&] { return editorFocused(app.id) && IsWindowVisible(panel) && !IsIconic(app.id.hwnd); }),
            "explicit show restores a minimized group with an open document");
    require(until([&] { return click(list, center(bounds(list))); }, 700) &&
            until([&] { return GetForegroundWindow() == panel; }),
            "sidebar owns foreground when the last document is closed from its editor");
    require(backend.close(app.id) && until([&] { return !IsWindow(app.id.hwnd) && tabCount(list) == 0; }),
            "native Notepad4 close removes the last document");
    require(until([&] { return !IsWindowVisible(panel); }) && SUCCEEDED(Shell_NotifyIconGetRect(&icon, &trayRect)),
            "closing the final document hides the foreground sidebar and leaves its tray icon");
    require(focusBackdrop(), "unrelated window remains available while the group is empty");
    reveal();
    require(!until([&] { return IsWindowVisible(panel) || GetForegroundWindow() != backdrop; }, 450),
            "explicit show cannot reveal an empty sidebar or take foreground");
    const auto reopened = open();
    require(button(panel, minButton) && until([&] { return IsIconic(reopened.id.hwnd) && !IsWindowVisible(panel); }),
            "minimize the reopened document before closing it");
    require(backend.close(reopened.id) && until([&] { return !IsWindow(reopened.id.hwnd) && tabCount(list) == 0; }),
            "native close removes the final minimized document");
    const auto reopenedAfterMinimize = open();
    PostMessageW(panel, WM_CLOSE, 0, 0);
    require(until([&] { return !IsWindow(panel); }) && IsWindow(reopenedAfterMinimize.id.hwnd),
            "tray app exits without closing Notepad4");
    PostMessageW(reopenedAfterMinimize.id.hwnd, WM_CLOSE, 0, 0);
    PostMessageW(backdrop, WM_CLOSE, 0, 0);
    require(until([&] { return !IsWindow(reopenedAfterMinimize.id.hwnd) && !IsWindow(backdrop); }),
            "close the isolated standby fixtures");
    passed("TC-30 last document closes, empty restore stays hidden, reopening after normal and minimized close, group restore");
}

std::vector<POINT> verifyColors(HWND panel, HWND list, HWND preview, const WindowId& editor, Appearance appearance,
                                std::wstring_view title, const fs::path& evidence) {
    require(editorFocused(editor), "theme validation targets the foreground test editor");
    const auto selected = bounds(findRow(list, title).button);
    const auto unselected = bounds(findRow(list, L"sidebar-alpha").button);
    const auto sideTitle = bounds(FindWindowExW(panel, nullptr, L"Static", L"Notepad4 Sidebar"));
    const auto checkbox = bounds(GetDlgItem(panel, markdownControl));
    const auto header = bounds(FindWindowExW(preview, nullptr, L"Static", nullptr));
    const auto richEdit = FindWindowExW(preview, nullptr, L"RICHEDIT50W", nullptr);
    const auto content = bounds(richEdit);
    const auto panelBounds = bounds(panel), previewBounds = bounds(preview);
    const Rect image{panelBounds.left, panelBounds.top, previewBounds.right, previewBounds.bottom};
    const auto colors = palette(appearance);
    const auto canvas = colors.canvas.value(), foreground = colors.text.value(), hyperlink = colors.link.value();
    const auto code = colors.code.value(), quoteColor = colors.secondary.value(), surface = colors.surface.value();
    const auto selection = colors.selection.value();
    std::vector<POINT> links;
    ScreenPixels screen;
    const bool painted = until([&] {
        if (!editorFocused(editor) || !IsWindowVisible(panel) || !IsWindowVisible(preview) ||
            content.width() <= 0 || content.height() <= 0) return false;
        screen = capture(image);
        const auto paragraph = capture(content);
        const auto main = paragraph.textLines(foreground);
        const auto codeLines = paragraph.textLines(code);
        links = paragraph.textLines(hyperlink);
        if (main.size() < 3 || codeLines.empty() || links.size() != 2) return false;
        const Rect codeRow{content.left, codeLines.front().y, content.right, codeLines.front().y + pixels(16, GetDpiForWindow(richEdit))};
        return screen.count(sideTitle, foreground) >= 5 && screen.count(sideTitle, surface) >= 100 &&
               screen.count(checkbox, foreground) >= 5 &&
               (screen.count(checkbox, surface) >= 100 || screen.count(checkbox, selection) >= 100) &&
               screen.count(selected, foreground) >= 5 && screen.count(selected, selection) >= 100 &&
               screen.count(unselected, foreground) >= 5 && screen.count(unselected, canvas) >= 100 &&
               screen.count(header, foreground) >= 5 && screen.count(header, surface) >= 100 &&
               screen.count(content, quoteColor) >= 5 && screen.count(content, canvas) >= 100 &&
               screen.count(codeRow, foreground) >= 5 && screen.count(codeRow, code) >= 20;
    }, 3300);
    if (!screen.bgr.empty()) {
        require(screen.save(evidence), "save the test group only as evidence");
        if (!painted) {
            std::cout << "pixels title=" << screen.count(sideTitle, foreground) << " checkbox=" << screen.count(checkbox, foreground)
                      << " selected=" << screen.count(selected, selection) << "/" << screen.count(selected, foreground)
                      << " normal=" << screen.count(unselected, foreground) << " header=" << screen.count(header, foreground)
                      << " preview=" << screen.count(content, foreground) << " code=" << screen.count(content, code)
                      << " quote=" << screen.count(content, quoteColor) << " link=" << screen.count(content, hyperlink)
                      << " link_lines=" << links.size() << std::endl;
        }
    }
    require(painted, "desktop shows the actual paired text and background colors for all checked controls and Markdown styles");
    const double minimum = std::min({contrast(foreground, surface), contrast(foreground, canvas), contrast(foreground, selection),
                                     contrast(quoteColor, canvas), contrast(foreground, code), contrast(hyperlink, canvas)});
    require(minimum >= 4.5, "observed text and background colors meet 4.5:1 contrast");
    std::cout << "TC-31 " << (appearance == Appearance::Dark ? "dark" : "light") << " minimum_contrast=" << minimum << std::endl;
    return links;
}

void verifyTabLabels(HWND panel, HWND list, const WindowId& a, const WindowId& b,
                     const fs::path& runDir, const Win32Backend& backend) {
    const auto aTitle = backend.title(a);
    const auto bTitle = backend.title(b);
    const auto aButton = findRow(list, aTitle).button;
    const auto bButton = findRow(list, bTitle).button;
    require(aButton != bButton && tabSelected(bButton), "same filenames keep distinct native and selected rows");
    IAccessible* accessible{};
    require(SUCCEEDED(AccessibleObjectFromWindow(aButton, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
                                                reinterpret_cast<void**>(&accessible))) && accessible,
            "wrapped native button exposes accessibility information");
    VARIANT self{};
    self.vt = VT_I4;
    self.lVal = CHILDID_SELF;
    BSTR accessibleName{};
    const auto named = SUCCEEDED(accessible->get_accName(self, &accessibleName)) && accessibleName && accessibleName == aTitle;
    SysFreeString(accessibleName);
    accessible->Release();
    require(named, "accessible name contains the complete original path");

    const auto dpi = GetDpiForWindow(panel);
    const bool aFirst = bounds(aButton).top < bounds(bButton).top;
    const auto firstButton = aFirst ? aButton : bButton;
    const auto lastButton = aFirst ? bButton : aButton;
    const auto& firstEditor = aFirst ? a : b;
    const auto& lastEditor = aFirst ? b : a;
    const int wideHeight = bounds(aButton).height();
    require(button(panel, maxButton) && until([&] { return listArea(list).height() > 1000; }), "maximize both long tabs into view");
    for (int i = 0; i < 3; ++i) PostMessageW(panel, WM_COMMAND, 109, 0); // Narrower
    require(until([&] { return frame(panel).width() == pixels(140, dpi) && bounds(aButton).height() > wideHeight; }),
            "narrow width reflows each tab and increases its measured height");
    movePointer(center(frame(b.hwnd)));

    const auto checkColors = [&](Appearance appearance, const wchar_t* image) {
        const auto colors = palette(appearance);
        ScreenPixels screen;
        int nameLines = 0, dirLines = 0, firstHighlight = 0, lastHighlight = 0, dividerLines = 0;
        const bool ready = until([&] {
            const auto viewport = listArea(list);
            auto first = bounds(firstButton), last = bounds(lastButton);
            first.right = last.right = viewport.right;
            if (first.top < viewport.top || last.bottom > viewport.bottom) return false;
            const Rect region{first.left, first.top, first.right, last.bottom};
            screen = capture(region);
            const auto rowPixels = capture(first);
            nameLines = static_cast<int>(rowPixels.textLines(colors.text.value()).size());
            dirLines = static_cast<int>(rowPixels.textLines(colors.secondary.value()).size());
            firstHighlight = screen.count(first, colors.link.value());
            lastHighlight = screen.count(last, colors.link.value());
            dividerLines = 0;
            for (int y = first.bottom - 3; y <= first.bottom + 1; ++y) {
                const Rect line{first.left, y, first.right, y + 1};
                if (screen.count(line, colors.border.value()) >= first.width() * 4 / 5) ++dividerLines;
            }
            return nameLines >= 3 && dirLines >= 2 && firstHighlight > 10 && lastHighlight > 10 && dividerLines == 1;
        }, 3500);
        require(!screen.bgr.empty() && screen.save(runDir / image), "capture the actual native wrapped rows");
        if (!ready) std::cout << "filename_lines=" << nameLines << " directory_lines=" << dirLines << " accents=" <<
              firstHighlight << '/' << lastHighlight << " divider_lines=" << dividerLines << '\n';
        require(ready, "filename and directory wrap, differing directory is accented, and a 1px divider separates the rows");
        require(contrast(colors.link.value(), colors.canvas.value()) >= 4.5 &&
                contrast(colors.link.value(), colors.selection.value()) >= 4.5 &&
                contrast(colors.secondary.value(), colors.selection.value()) >= 4.5,
                "actual directory colors have readable contrast in a selected row");
    };
    checkColors(Appearance::Light, L"tab-labels-light.bmp");
    require(returnToEditor(b) && PostMessageW(b.hwnd, WM_COMMAND, 40479, 0), "activate the fixture's native dark theme");
    checkColors(Appearance::Dark, L"tab-labels-dark.bmp");
    require(PostMessageW(b.hwnd, WM_COMMAND, 40478, 0), "restore the light theme in the test fixture");
    passed("TC-34 wraps both fields and paints same-name directory highlights and dividers in light and dark");

    require(click(lastButton, center(bounds(lastButton))) && until([&] { return editorFocused(lastEditor) && tabSelected(lastButton); }),
            "select the later same-name document before scrolling back to the first");
    require(button(panel, maxButton) && until([&] { return bounds(firstButton).height() > listArea(list).height(); }),
            "a long tab is taller than the restored viewport");
    listQuery(list, WM_VSCROLL, SB_TOP);
    const auto viewport = listArea(list);
    require(bounds(firstButton).top == viewport.top, "first long tab begins at the top of the list");
    listQuery(list, WM_VSCROLL, SB_LINEDOWN);
    require(bounds(firstButton).top < viewport.top && bounds(firstButton).bottom > viewport.top,
            "line scroll moves within the same long tab");
    for (int i = 0; bounds(firstButton).bottom > viewport.bottom && i < 30; ++i) listQuery(list, WM_VSCROLL, SB_LINEDOWN);
    const auto tail = bounds(firstButton);
    require(tail.bottom > viewport.top && tail.bottom <= viewport.bottom && tabSelected(lastButton),
            "the directory tail scrolls into view before the selected item changes");
    require(capture(viewport).save(runDir / L"tab-labels-scroll-tail.bmp"), "capture the visible directory tail");
    const POINT lowerPart{tail.left + pixels(18, dpi), tail.bottom - pixels(8, dpi)};
    require(click(firstButton, lowerPart) && until([&] { return editorFocused(firstEditor) && tabSelected(firstButton); }),
            "clicking the lower directory part activates the right Notepad4 window");
    require(clickLink(firstButton, lowerPart, true, false) && until([&] { return backend.menuOpen(panel); }),
            "right-click on a wrapped directory opens its row context menu");
    require(key(panel, VK_ESCAPE) && until([&] { return !backend.menuOpen(panel); }), "dismiss the native row menu");
    require(PostMessageW(lastEditor.hwnd, WM_CLOSE, 0, 0) && until([&] { return !IsWindow(lastEditor.hwnd) && tabCount(list) == 1; }),
            "close the other isolated same-name document normally");
    require(until([&] {
        const auto sample = capture(listArea(list));
        return !sample.bgr.empty() && sample.count(listArea(list), palette(Appearance::Light).link.value()) == 0;
    }), "a unique remaining document loses its difference highlight");
    passed("TC-35 pixel scrolling, full-row activation and context menu, highlight removed after peer closes");
}

enum class PreviewFixture { Anchors, Mermaid, Table };

int runMarkdownPreview(const fs::path& source, const fs::path& runDir, PreviewFixture fixture = PreviewFixture::Anchors,
                       const fs::path& sample = {}, std::wstring_view sampleLink = {}, std::wstring_view sampleHeading = {}) {
    Fixtures fixtures;
    const auto editor = stage(source, runDir / L"editor", L"Notepad4.exe");
    const bool mermaid = fixture == PreviewFixture::Mermaid;
    const bool table = fixture == PreviewFixture::Table;
    constexpr std::string_view chart = "# Mermaid 预览\r\n\r\n```mermaid\r\nflowchart TB\r\n"
        "subgraph cloud[\"中文分组\"]\r\nA[\"网关\"] -->|\"发送\"| B[\"服务\"]\r\n"
        "B -.->|\"返回\"| A\r\nend\r\nA <-->|\"双向\"| C{\"现场端\"}\r\n"
        "style cloud fill:#edf4fb,stroke:#6583a1,color:#172e48\r\n```\r\n\r\n"
        "~~~mermaid\r\nflowchart TB\r\nX -->\r\n~~~";
    fs::path file;
    if (!sample.empty()) file = stage(sample, runDir / L"docs", sample.filename().c_str());
    else if (mermaid) file = document(runDir / L"docs", L"mermaid-fixture.md", chart);
    else if (table) file = document(runDir / L"docs", L"table-fixture.md",
        "# Markdown 表格\r\n\r\n| 组件 | 职责 | 状态 |\r\n| --- | :---: | ---: |\r\n"
        "| 网关 | 建立会话并转发命令 | 已连接 |\r\n| 服务 | 核验目标，执行命令，再把设备回执返回到对应的会话 | 在线 |\r\n"
        "| 发送卡 | 执行读写 | 就绪 |\r\n\r\n表格后的正文。");
    else {
        std::string text = "# Anchor fixture\r\n\r\n"
                           "- [Numbered heading](#81-设置亮度)\r\n"
                           "- [Encoded duplicate](#%E9%87%8D%E5%A4%8D-1)\r\n"
                           "- [Missing heading](#absent)\r\n\r\n"
                           "[External link](./local.txt)\r\n\r\n"
                           "| A | B |\r\n| --- | --- |\r\n| 1 | 2 |\r\n\r\n"
                           "```md\r\n# Not a heading\r\n```\r\n\r\n";
        const std::string spacer = "A paragraph between heading targets.\r\n\r\n";
        for (int i = 0; i < 36; ++i) text += spacer;
        text += "### 8.1 设置亮度\r\n\r\n## 重复\r\n\r\n";
        for (int i = 0; i < 36; ++i) text += spacer;
        text += "## 重复\r\n\r\nSecond duplicate body.\r\n\r\n[Back to top](#)\r\n\r\n";
        for (int i = 0; i < 36; ++i) text += spacer;
        file = document(runDir / L"docs", L"anchor-fixture.md", text);
    }

    const Win32Backend backend;
    const auto app = awaitEditor(backend, editor, fixtures.start(editor, L"/n " + quote(file), true).id);
    const auto monitor = monitorOf(app.id.hwnd);
    const int left = monitor.work.left + pixels(30, monitor.dpi), top = monitor.work.top + pixels(36, monitor.dpi);
    const int width = std::min(pixels(620, monitor.dpi), (monitor.work.right - left) / 2);
    const int height = std::min(pixels(540, monitor.dpi), monitor.work.bottom - top);
    const Rect editorRect{left, top, left + width, top + height};
    require(backend.move(app.id, editorRect) && until([&] { return sameFrame(frame(app.id.hwnd), editorRect); }),
            "position dedicated Notepad4 window");
    backend.activate(app.id);
    if (!until([&] { return editorFocused(app.id); }, 650)) {
        const HWND input = FindWindowExW(app.id.hwnd, nullptr, L"Scintilla", nullptr);
        click(input, center(bounds(input)));
    }
    if (!editorFocused(app.id)) {
        std::cout << "Bring this run's Notepad4 fixture to the foreground." << std::endl;
        require(until([&] { return editorFocused(app.id); }, mermaid ? 45000 : 20000), "focus the test editor");
    }

    const auto sink = std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)>(
        CreateWindowW(L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr),
        DestroyWindow);
    constexpr UINT ready = WM_APP + 1, error = WM_APP + 2;
    PreviewWindow preview;
    require(sink && preview.create(sink.get(), ready, error), "create an isolated production Rich Edit preview");
    const auto title = backend.title(app.id);
    const MarkdownPane pane{{app.id, 1, std::wstring(markdownDocument(title))},
                            {left + width, top, left + 2 * width, top + height}, monitor.dpi};
    preview.show(pane);
    HWND content{};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM param) -> BOOL {
        const auto rich = FindWindowExW(window, nullptr, L"RICHEDIT50W", nullptr);
        if (!rich) return TRUE;
        *reinterpret_cast<HWND*>(param) = rich;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&content));
    require(content && IsWindowVisible(content), "show the preview beside the test editor");
    unsigned missing = 0, openFailures = 0;
    const auto pump = [&] {
        MSG event{};
        while (PeekMessageW(&event, nullptr, 0, 0, PM_REMOVE)) {
            if (event.hwnd == sink.get() && event.message == ready) preview.refresh();
            else if (event.hwnd == sink.get() && event.message == error) {
                if (event.wParam == static_cast<WPARAM>(PreviewLinkError::MissingHeading)) ++missing;
                else ++openFailures;
            }
            else DispatchMessageW(&event);
        }
    };
    const auto find = [&](std::wstring_view label) {
        FINDTEXTEXW query{{0, -1}, label.data(), {}};
        return SendMessageW(content, EM_FINDTEXTEXW, FR_DOWN | FR_MATCHCASE, reinterpret_cast<LPARAM>(&query));
    };
    if (table) {
        const auto area = bounds(content);
        const int sampleLeft = area.left + area.width() / 8, sampleRight = area.right - area.width() / 8;
        const int minCoverage = (sampleRight - sampleLeft) * 3 / 4;
        for (const auto theme : {Appearance::Dark, Appearance::Light}) {
            preview.setAppearance(theme);
            preview.show(pane);
            ScreenPixels screen;
            const auto colors = palette(theme);
            require(until([&] {
                pump();
                if (!editorFocused(app.id) || find(L"发送卡") < 0) return false;
                screen = capture(area);
                unsigned borders = 0;
                for (int y = area.top; y < area.bottom; ++y) {
                    if (screen.count({sampleLeft, y, sampleRight, y + 1}, colors.secondary.value()) >= minCoverage) ++borders;
                }
                return borders >= 5 && screen.count(area, colors.canvas.value()) > 100;
            }, 4500), "the table frame and every horizontal divider use the current theme");
            const auto image = theme == Appearance::Dark ? L"table-dark.bmp" : L"table-light.bmp";
            require(screen.save(runDir / image), "capture the themed Markdown table in the native preview");
        }
        passed("TC-31 table borders and row separators use the preview palette in both themes");
        return 0;
    }
    if (mermaid) {
        Microsoft::WRL::ComPtr<IRichEditOle> rich;
        require(SendMessageW(content, EM_GETOLEINTERFACE, 0, reinterpret_cast<LPARAM>(rich.GetAddressOf())) && rich,
                "read embedded images from the actual Rich Edit control");
        const auto area = bounds(content);
        const int diagrams = sample.empty() ? 1 : 4;
        std::cout << "Mermaid preview DPI " << monitor.dpi << ", viewport " << area.width() << 'x' << area.height() << '\n';
        const auto checkTheme = [&](Appearance theme, const wchar_t* image) {
            preview.setAppearance(theme);
            preview.show(pane);
            ScreenPixels screen;
            const bool painted = until([&] {
                pump();
                if (!editorFocused(app.id)) return false;
                screen = capture(area);
                return rich->GetObjectCount() == diagrams && screen.count(area, RGB(0xed, 0xf4, 0xfb)) > 100 &&
                       screen.count(area, palette(theme).canvas.value()) > 100;
            }, 5000);
            if (!painted) std::cout << "images=" << rich->GetObjectCount() << " fill=" << screen.count(area, RGB(0xed, 0xf4, 0xfb))
                                    << " canvas=" << screen.count(area, palette(theme).canvas.value())
                                    << " fallback=" << find(L"flowchart TB") << '\n';
            require(screen.save(runDir / image), "save the actual diagram pixels painted by the preview");
            require(painted, "all flowcharts are embedded and the subgraph fill is painted with the intended theme");
        };
        checkTheme(Appearance::Light, L"mermaid-light.bmp");
        checkTheme(Appearance::Dark, L"mermaid-dark.bmp");
        passed("TC-38 flowcharts and their subgraph colors appear beside real Notepad4 in light and dark");
        if (!sample.empty()) {
            REOBJECT first{};
            first.cbStruct = sizeof(first);
            Microsoft::WRL::ComPtr<ITextDocument> document;
            Microsoft::WRL::ComPtr<ITextRange> range;
            require(SUCCEEDED(rich->GetObject(0, &first, REO_GETOBJ_NO_INTERFACES)) && SUCCEEDED(rich.As(&document)) &&
                    SUCCEEDED(document->Range(first.cp, first.cp + 1, range.GetAddressOf())) &&
                    SUCCEEDED(range->ScrollIntoView(tomStart)), "scroll to the first rendered flowchart");
            RedrawWindow(content, nullptr, nullptr, RDW_UPDATENOW | RDW_INVALIDATE);
            require(capture(area).save(runDir / L"mermaid-diagram.bmp"), "capture the flowchart in the visible preview");
            return 0;
        }
        require(find(L"X -->") >= 0, "invalid diagram remains visible as source");
        const bool repaired = key(app.id.hwnd, VK_END, VK_CONTROL) && key(app.id.hwnd, VK_UP) &&
            key(app.id.hwnd, VK_END) && type(app.id, L" Y[完成]");
        if (!repaired) std::cout << "SendInput error=" << GetLastError() << " editor_focused=" << editorFocused(app.id) << '\n';
        require(repaired, "repair the broken diagram directly in the test editor");
        require(until([&] { pump(); return rich->GetObjectCount() == 2 && find(L"X -->") < 0 && editorFocused(app.id); }, 4000),
                "unsaved diagram repair updates the image without taking the edit focus");
        std::ifstream saved(file, std::ios::binary);
        const std::string disk{std::istreambuf_iterator<char>(saved), std::istreambuf_iterator<char>()};
        require(disk == chart, "the on-disk fixture remains unchanged by the preview");
        require(key(app.id.hwnd, 'Z', VK_CONTROL) && until([&] {
            pump();
            return rich->GetObjectCount() == 1 && find(L"X -->") >= 0;
        }, 4000), "undoing the repair restores the code fallback");
        passed("TC-38 invalid source, unsaved diagram refresh, live undo, disk and editor focus");
        return 0;
    }
    const auto firstLine = [&] {
        const auto line = SendMessageW(content, EM_GETFIRSTVISIBLELINE, 0, 0);
        return static_cast<LONG>(SendMessageW(content, EM_LINEINDEX, line, 0));
    };
    const auto visibleStart = [&] {
        wchar_t text[129]{};
        const LONG start = firstLine();
        TEXTRANGEW range{{start, start + 128}, text};
        SendMessageW(content, EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&range));
        return std::wstring(text);
    };
    const auto linkPoint = [&](std::wstring_view text) {
        require(until([&] { pump(); return find(text) >= 0; }, 4500), "link label is rendered by the real editor preview");
        POINT point{};
        SendMessageW(content, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&point), find(text));
        point.x += pixels(3, monitor.dpi);
        point.y += pixels(7, monitor.dpi);
        ClientToScreen(content, &point);
        return point;
    };
    const auto leftClick = [&](POINT point) {
        if (!editorFocused(app.id) || WindowFromPoint(point) != content) return false;
        INPUT input[]{absolutePointerMove(point), {INPUT_MOUSE}, {INPUT_MOUSE}};
        input[1].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        input[2].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        return SendInput(static_cast<UINT>(std::size(input)), input, sizeof(INPUT)) == std::size(input);
    };
    const auto clickLabel = [&](std::wstring_view text) {
        require(leftClick(linkPoint(text)), "physically left-click the rendered link");
    };
    const auto jump = [&](std::wstring_view link, std::wstring_view heading) {
        const auto before = firstLine();
        clickLabel(link);
        const bool reached = until([&] { pump(); return firstLine() != before && visibleStart().starts_with(heading); });
        if (!reached) std::cout << "viewport_char_start=" << before << " -> " << firstLine()
                               << " missing=" << missing << std::endl;
        require(reached, "left-click puts the exact target heading at the top of the viewport");
        require(editorFocused(app.id), "anchor navigation preserves Notepad4 editing focus");
        std::cout << "PASS TC-36 visible heading " << utf8(heading.substr(0, heading.find(L'\r'))) << std::endl;
    };
    if (!sample.empty()) {
        jump(sampleLink, sampleHeading);
        return 0;
    }
    const auto number = linkPoint(L"Numbered heading");
    require(capture(bounds(content)).save(runDir / L"anchors-before.bmp"), "capture links before navigation");
    const auto topLine = firstLine();
    require(leftClick({number.x + pixels(180, monitor.dpi), number.y}), "left-click blank space after the link");
    clickLabel(L"External link");
    require(drag(GetParent(content), number, {number.x + pixels(55, monitor.dpi), number.y}),
            "drag across link text without clicking it");
    require(!until([&] {
        pump();
        return firstLine() != topLine || missing || openFailures || !editorFocused(app.id);
    }, 350), "blank space, plain left-click on a file link and dragging text cause no navigation");
    passed("TC-36 left-click on blank space or an external link, and drag, do not navigate");
    jump(L"Numbered heading", L"8.1 设置亮度");
    require(capture(bounds(content)).save(runDir / L"anchors-after.bmp"), "capture the exact target after navigation");
    preview.setAppearance(Appearance::Dark);
    preview.show(pane);
    const auto area = bounds(content);
    const Rect headingArea{area.left, area.top, area.right, area.top + pixels(42, monitor.dpi)};
    const auto dark = palette(Appearance::Dark);
    require(until([&] {
        pump();
        const auto paint = capture(headingArea);
        return visibleStart().starts_with(L"8.1 设置亮度") &&
               paint.count(headingArea, dark.text.value()) >= 5 && paint.count(headingArea, dark.canvas.value()) >= 5;
    }), "dark headline uses readable text and background after a preview refresh");
    passed("TC-36 dark heading stays legible and retains the current anchor position");
    SendMessageW(content, WM_VSCROLL, SB_TOP, 0);
    jump(L"Encoded duplicate", L"重复\rSecond duplicate body.");
    jump(L"Back to top", L"Anchor fixture");
    const auto before = firstLine();
    clickLabel(L"Missing heading");
    require(until([&] { pump(); return missing == 1; }) && firstLine() == before && editorFocused(app.id),
            "missing anchor reports that the heading is absent and keeps scroll and focus");
    passed("TC-36 percent-encoded duplicate, return to top and missing target");
    return 0;
}

int run(const fs::path& exe, const fs::path& source, const fs::path& host, const fs::path& runDir,
        bool performance, bool record, bool geometry, bool saveAs, bool markdown, bool trayThemeLinks, bool wrappedTabs) {
    require(!FindWindowW(sideClass, nullptr), "close any pre-existing Sidebar before validating");
    const auto editor = stage(source, runDir / L"editor", L"Notepad4.exe");
    const auto otherEditor = stage(source, runDir / L"other-editor", L"Notepad4.exe");
    const auto sidebar = stage(exe, runDir / L"sidebar", L"Notepad4Sidebar.exe");
    Fixtures fixtures;
    Win32Backend backend;
    LoopbackPage web;
    fs::path localFile;
    if (trayThemeLinks || wrappedTabs) {
        document(editor.parent_path(), L"Notepad4.ini", "[Notepad4]\r\n[Settings]\r\n[Settings2]\r\nShellUseSystemMRU=0\r\n");
        document(editor.parent_path(), L"Notepad4 DarkTheme.ini", "[Global Styles]\r\n"
                 "Default Code Style=font:$(Code); fore:#D4D4D4; back:#1E1E1E\r\n"
                 "Default Text Style=font:$(Text); fore:#D4D4D4; back:#1E1E1E\r\n"
                 "[Markdown]\r\nCode Block=back:#303030; eolfilled\r\n"
                 "Block Quote=fore:#F6D89C; back:#333B38; eolfilled\r\n");
    }
    if (trayThemeLinks) {
        const auto traySidebar = stage(exe, runDir / L"tray-sidebar", L"Notepad4Sidebar.exe");
        verifyTray(fixtures, backend, traySidebar, editor, host, runDir);
        require(web.listen(), "start a loopback-only HTTP fixture");
        localFile = document(runDir / L"docs", L"链接 目标.txt", "Explorer link fixture\r\n");
    }
    const std::wstring longName = L"README-项目说明与接口文档😀-" + std::wstring(36, L'W') + L"-文件名末尾.md";
    const auto aFile = wrappedTabs
        ? document(runDir / L"labels" / L"North_甲方_workspace" / L"共同尾目录-完整显示", longName.c_str(), "north\r\n")
        : document(runDir / L"docs", L"sidebar-alpha.txt", "alpha\r\n");
    const auto bFile = wrappedTabs
        ? document(runDir / L"labels" / L"South_乙方_workspace" / L"共同尾目录-完整显示", longName.c_str(), "south\r\n")
        : trayThemeLinks
        ? document(runDir / L"docs", L"sidebar-beta.MD", "# 本地标题 😀 HHHHH\r\n\r\n**bold fixture BBBBB**\r\n\r\n"
                   "> Quote QQQQQ\r\n\r\n```text\r\nCode CCCCC\r\n```\r\n\r\n"
                   "[Browser website WWWWW](" + web.url() + ")\r\n\r\n"
                   "[Explorer location EEEEE](./%E9%93%BE%E6%8E%A5%20%E7%9B%AE%E6%A0%87.txt)\r\n")
        : markdown
        ? document(runDir / L"docs", L"sidebar-beta.MD", "# 本地标题 😀\r\n\r\n**bold fixture**\r\n\r\n| Header | Value |\r\n| --- | --- |\r\n| A | B |\r\n")
        : document(runDir / L"docs", L"sidebar-beta.txt", "beta\r\n");
    const auto outside = awaitEditor(backend, otherEditor, fixtures.start(otherEditor, L"/n", true).id);
    const auto a = awaitEditor(backend, editor, fixtures.start(editor, L"/n " + quote(aFile), true).id);
    const auto b = awaitEditor(backend, editor, fixtures.start(editor, L"/n " + quote(bFile), true).id);
    require(backend.title(a.id).find(aFile.filename().native()) != std::wstring::npos &&
            backend.title(b.id).find(bFile.filename().native()) != std::wstring::npos, "open exact fixture documents");
    const Rect bStart{410, 240, 1260, wrappedTabs ? 606 : 840};
    require(backend.move(a.id, {320, 210, 1120, 790}) && backend.move(b.id, bStart) && until([&] {
        return sameFrame(frame(a.id.hwnd), {320, 210, 1120, 790}) && sameFrame(frame(b.id.hwnd), bStart);
    }), "set distinct pre-management positions");
    const Rect originalA = frame(a.id.hwnd), originalB = frame(b.id.hwnd), originalOutside = frame(outside.id.hwnd);
    const auto monitor = monitorOf(b.id.hwnd);
    std::cout << "DPI " << monitor.dpi << " monitors " << GetSystemMetrics(SM_CMONITORS) << std::endl;
    showRect("screen", monitor.screen);
    showRect("work", monitor.work);
    SetForegroundWindow(b.id.hwnd);
    if (GetForegroundWindow() != b.id.hwnd) click(b.id.hwnd, captionPoint(b.id.hwnd, HTCAPTION));
    if (!until([&] { return GetForegroundWindow() == b.id.hwnd; }, 650)) {
        std::cout << "Bring this run's sidebar-beta fixture to the foreground." << std::endl;
        require(until([&] { return GetForegroundWindow() == b.id.hwnd; }, 20000), "fixture editor starts in foreground");
    }
    const auto app = fixtures.start(sidebar, L"--portable --diagnostics --editor " + quote(editor));
    const HWND panel = awaitWindow(sideClass, app.id);
    HWND list{};
    const bool ready = until([&] {
        list = GetDlgItem(panel, listControl);
        return list && tabCount(list) == 2 && sameFrame(frame(a.id.hwnd), frame(b.id.hwnd));
    });
    if (!ready) {
        std::cout << "sidebar rows=" << (list ? tabCount(list) : -1)
                  << " expected image windows=" << backend.discover(editor.native()).windows.size()
                  << " visible=" << IsWindowVisible(panel) << std::endl;
        showRect("alpha", frame(a.id.hwnd));
        showRect("beta", frame(b.id.hwnd));
    }
    require(ready, "registered selected edition and aligned both existing windows");
    require(frame(outside.id.hwnd) == originalOutside, "second editor installation was left untouched");
    passed("TC-01 existing windows, exact executable path, background-window alignment");

    require(until([&] { return IsWindowVisible(panel) != FALSE; }), "sidebar visible with editor foreground");
    if (wrappedTabs) {
        verifyTabLabels(panel, list, a.id, b.id, runDir, backend);
        return 0;
    }
    const auto clickTab = [&](std::wstring_view name, const WindowId& target) {
        const auto row = findRow(list, name);
        const auto start = GetTickCount64();
        require(click(row.button, row.point), "click unobscured native sidebar row");
        require(until([&] { return editorFocused(target) && tabSelected(row.button); }, 900),
                "clicked row reaches real editor focus and selection");
        return GetTickCount64() - start;
    };

    if (markdown || trayThemeLinks) {
        const auto scintilla = FindWindowExW(b.id.hwnd, nullptr, L"Scintilla", nullptr);
        require(until([&] { return editorFocused(b.id); }) && key(b.id.hwnd, VK_END, VK_CONTROL) && type(b.id, L"未保存探针"),
                "edit dedicated Markdown fixture in real Notepad4");
        const bool unsaved = until([&] {
            const auto text = controlText(scintilla);
            return text.find(L"本地标题 😀") != std::wstring::npos && text.find(L"未保存探针") != std::wstring::npos;
        });
        key(b.id.hwnd, 'Z', VK_CONTROL);
        require(unsaved && !fileContains(bFile, "未保存探针"), "standard cross-process WM_GETTEXT returns unsaved UTF-16 text");
        passed("FR-17 native Notepad4 returns unsaved Unicode text through WM_GETTEXT");

        const auto checkbox = GetDlgItem(panel, markdownControl);
        const auto previewWindow = [&] {
            const HWND window = FindWindowW(L"Notepad4Sidebar.MarkdownPreview", nullptr);
            DWORD pid{};
            GetWindowThreadProcessId(window, &pid);
            return pid == app.id && IsWindowVisible(window) ? window : nullptr;
        };
        const auto previewText = [&] { return controlText(FindWindowExW(previewWindow(), nullptr, L"RICHEDIT50W", nullptr), 512); };
        const auto hasPreviewText = [&](std::wstring_view text) { return previewWindow() && previewText().find(text) != std::wstring::npos; };
        const auto halfLayout = [&](Rect full) {
            const auto preview = previewWindow();
            const int seam = full.left + full.width() / 2;
            const Rect expectedEditor{full.left, full.top, seam, full.bottom};
            return preview && sameFrame(frame(preview), Rect{seam, full.top, full.right, full.bottom}) &&
                   sameFrame(frame(a.id.hwnd), expectedEditor) && sameFrame(frame(b.id.hwnd), expectedEditor);
        };
        require(checkbox && listQuery(checkbox, BM_GETCHECK) == BST_UNCHECKED && !previewWindow(), "preview opt-in starts off");
        const auto normal = frame(b.id.hwnd);
        const auto switchStyle = [&](Appearance style) {
            const UINT command = style == Appearance::Dark ? 40479 : 40478; // Notepad4 v26.10 native View menu.
            std::uint32_t nativeColor{}, sideColor{};
            const bool changed = PostMessageW(b.id.hwnd, WM_COMMAND, command, 0) && until([&] {
                nativeColor = static_cast<std::uint32_t>(listQuery(scintilla, 2482, 0));
                const auto activeRow = bounds(findRow(list, L"sidebar-beta").button);
                const auto painted = capture(activeRow);
                const auto color = palette(style).text.value();
                sideColor = painted.count(activeRow, color) >= 5 ? color : 0;
                return editorAppearance(nativeColor) == style && sideColor == palette(style).text.value();
            }, 2400);
            if (!changed) std::cout << "theme command=" << command << " native_background=" << std::hex << nativeColor
                                    << " sidebar_text=" << sideColor << std::dec << " editor_focus=" << editorFocused(b.id) << std::endl;
            require(changed, "sidebar follows the active Notepad4 style after its native menu command");
        };
        if (trayThemeLinks) {
            switchStyle(Appearance::Dark);
            require(!previewWindow(), "theme follows with Markdown preview switched off");
            switchStyle(Appearance::Light);
        }
        const auto memoryBefore = privateBytes(app.handle);
        const bool opened = button(panel, markdownControl) && until([&] {
            return halfLayout(normal) && editorFocused(b.id) && hasPreviewText(L"本地标题 😀");
        }, 3500);
        if (!opened) {
            std::cout << "checkbox=" << listQuery(checkbox, BM_GETCHECK) << " editor_focused=" << editorFocused(b.id)
                      << " sidebar_focused=" << (GetForegroundWindow() == panel) << " preview=" << previewWindow()
                      << " preview_text=" << utf8(previewText()) << '\n';
            showRect("editor before", normal);
            showRect("editor actual", frame(b.id.hwnd));
        }
        require(opened, "opt-in halves the floating layout and returns focus to Scintilla");
        if (trayThemeLinks) {
            movePointer(center(frame(b.id.hwnd)));
            verifyColors(panel, list, previewWindow(), b.id, Appearance::Light, L"sidebar-beta", runDir / L"theme-light.bmp");
            switchStyle(Appearance::Dark);
            const auto dark = verifyColors(panel, list, previewWindow(), b.id, Appearance::Dark, L"sidebar-beta", runDir / L"theme-dark.bmp");
            switchStyle(Appearance::Light);
            const auto light = verifyColors(panel, list, previewWindow(), b.id, Appearance::Light, L"sidebar-beta", runDir / L"theme-light-return.bmp");
            passed("TC-31 live light-dark-light across sidebar labels, rows and real Rich Edit typography");
            const auto content = [&] { return FindWindowExW(previewWindow(), nullptr, L"RICHEDIT50W", nullptr); };
            require(clickLink(content(), light.front(), false, true) && !until([&] { return web.requested(); }, 420),
                    "Ctrl+left-click does not open the link");
            require(clickLink(content(), light.front(), true, false) && !until([&] { return web.requested(); }, 420),
                    "right-click without Ctrl does not open the link");
            require(clickLink(content(), light.front(), true, true) && until([&] { return web.requested(); }, 6500),
                    "Ctrl+right-click opens the test route in the Windows default browser");
            require(returnToEditor(b.id) &&
                    until([&] { return editorFocused(b.id) && hasPreviewText(L"Explorer location"); }), "return from browser to the Notepad fixture");
            switchStyle(Appearance::Dark);
            require(until([&] { return capture(bounds(content())).textLines(palette(Appearance::Dark).link.value()).size() == 2; }),
                    "dark preview links are ready for real input");
            require(!explorerSelected(localFile) && clickLink(content(), dark.back(), true, true) &&
                    until([&] { return explorerSelected(localFile) != nullptr; }, 5300),
                    "Explorer selects the exact Unicode file located relative to the current Markdown document");
            passed("TC-32 Ctrl+right opens the default browser or selects the file in Windows Explorer");
            require(returnToEditor(b.id),
                    "return to source editor after Explorer handoff");
            const auto moved = runDir / L"另存为路径" / L"renamed-preview.md";
            const auto movedTarget = document(moved.parent_path(), localFile.filename().c_str(), "new relative target\r\n");
            const auto title = saveTo(backend, b.id, list, moved, "bold fixture", "TC-33 Markdown rename and move");
            require(title.find(moved.filename().native()) != std::wstring::npos &&
                    title.find(moved.parent_path().filename().native()) != std::wstring::npos, "updated tab has the new name and directory");
            clickTab(L"renamed-preview.md", b.id);
            require(until([&] { return halfLayout(normal) && hasPreviewText(L"Explorer location"); }), "preview resumes for the renamed document");
            require(!explorerSelected(movedTarget) && clickLink(content(), dark.back(), true, true) &&
                    until([&] { return explorerSelected(movedTarget) != nullptr; }, 5300),
                    "after native Save As, the same relative link selects the file in the new directory");
            passed("TC-33 same editor, new sidebar title and new relative-link base directory after Save As");
            return 0;
        }
        auto formatted = previewText();
        require(formatted.find(L"# 本地标题") == std::wstring::npos && formatted.find(L"bold fixture") != std::wstring::npos &&
                formatted.find(L"**bold fixture**") == std::wstring::npos && formatted.find(L"Header") != std::wstring::npos,
                "native preview displays headings, emphasis, Unicode and tables as rendered text");
        require(!(GetWindowLongPtrW(previewWindow(), GWL_EXSTYLE) & WS_EX_TOPMOST), "preview is an ordinary independent top-level window");
        passed("TC-26 default off, native formatted preview, floating split and focus preserved");

        require(key(b.id.hwnd, VK_HOME, VK_CONTROL) && until([&] { return editorFocused(b.id); }), "go to first previewed line");
        std::vector<std::uint64_t> refreshTimes;
        for (int n = 0; n < 20; ++n) {
            const std::wstring mark = L"live-" + std::to_wstring(n) + L" ";
            const auto started = GetTickCount64();
            const bool typed = type(b.id, mark);
            const bool painted = typed && until([&] { return hasPreviewText(mark) && editorFocused(b.id); }, 1300);
            if (!painted) std::cout << "edit=" << n << " typed=" << typed << " editor_focus=" << editorFocused(b.id)
                                    << " document_received=" << (controlText(scintilla).find(mark) != std::wstring::npos)
                                    << " preview_visible=" << (previewWindow() != nullptr)
                                    << " preview_received=" << hasPreviewText(mark) << std::endl;
            require(painted, "unsaved keyboard edits show in the preview without moving the caret to the renderer");
            refreshTimes.push_back(GetTickCount64() - started);
        }
        require(!fileContains(bFile, "live-19"), "rendered text remains unsaved on disk");
        summarize("TC-27 unsaved edit to visible Markdown", refreshTimes);

        require(key(b.id.hwnd, 'F', VK_CONTROL), "open real Notepad4 find dialog");
        HWND findDialog{};
        require(until([&] {
            findDialog = backend.popup(b.id);
            return findDialog && GetForegroundWindow() == findDialog && !previewWindow();
        }), "owned find dialog takes precedence over preview");
        require(key(findDialog, VK_ESCAPE) && until([&] { return editorFocused(b.id) && hasPreviewText(L"live-19"); }),
                "returning from the find dialog resumes live preview");

        clickTab(L"sidebar-alpha", a.id);
        require(until([&] { return !previewWindow() && sameFrame(frame(a.id.hwnd), normal) && sameFrame(frame(b.id.hwnd), normal); }),
                "switching to plain text hides the preview and restores the entire editor area");
        clickTab(L"sidebar-beta", b.id);
        require(until([&] { return halfLayout(normal) && hasPreviewText(L"live-19"); }), "return to Markdown restores the live preview");
        const Rect fill{monitor.work.left + pixels(200, monitor.dpi), monitor.work.top, monitor.work.right, monitor.work.bottom};
        require(button(panel, maxButton) && until([&] { return halfLayout(fill); }), "preview uses exact half of remaining maximized work area");
        clickTab(L"sidebar-beta", b.id);
        require(button(panel, markdownControl) && until([&] {
            return !previewWindow() && sameFrame(frame(b.id.hwnd), fill) && editorFocused(b.id);
        }), "unchecking hides preview and restores full width in maximized layout");
        require(button(panel, markdownControl) && until([&] { return halfLayout(fill) && hasPreviewText(L"live-19"); }),
                "re-enabling reconstructs current unsaved preview");
        require(button(panel, maxButton) && until([&] { return halfLayout(normal); }), "restore uses original floating width before dividing");
        require(button(panel, minButton) && until([&] { return IsIconic(a.id.hwnd) && IsIconic(b.id.hwnd) && !previewWindow(); }),
                "group minimize also hides the preview");
        PostMessageW(b.id.hwnd, WM_SYSCOMMAND, SC_RESTORE, 0);
        const bool resumed = until([&] { return halfLayout(normal) && editorFocused(b.id) && hasPreviewText(L"live-19"); });
        if (!resumed) {
            std::cout << "restore a_minimized=" << IsIconic(a.id.hwnd) << " b_minimized=" << IsIconic(b.id.hwnd)
                      << " editor_focused=" << editorFocused(b.id) << " preview=" << previewWindow() << '\n';
        }
        require(resumed, "restoring the group resumes its floating Markdown preview");
        passed("TC-28 ordinary tabs, checkbox, maximization and restore maintain the correct widths");

        std::string large = "# large-only-marker\r\n\r\n";
        while (large.size() < 160 * 1024) large += "Paragraph with **bold** and `formatting` for the live preview performance check.\r\n\r\n";
        const auto largeFile = document(runDir / L"docs", L"large.md", large);
        const auto largeEditor = awaitEditor(backend, editor, fixtures.start(editor, L"/n " + quote(largeFile), true).id);
        require(until([&] { return tabCount(list) == 3; }), "large document joins as a separate editor");
        clickTab(L"large.md", largeEditor.id);
        require(until([&] { return hasPreviewText(L"large-only-marker") && previewText().find(L"live-19") == std::wstring::npos; }, 2800),
                "large Markdown has the current tab content");
        std::vector<std::uint64_t> largeTimes;
        require(key(largeEditor.id.hwnd, VK_HOME, VK_CONTROL), "type into large Markdown fixture");
        for (int n = 0; n < 6; ++n) {
            const std::wstring mark = L"large-edit-" + std::to_wstring(n) + L" ";
            const auto started = GetTickCount64();
            require(type(largeEditor.id, mark) && until([&] { return hasPreviewText(mark) && editorFocused(largeEditor.id); }, 1800),
                    "large current document refreshes while leaving the editor focused");
            largeTimes.push_back(GetTickCount64() - started);
        }
        summarize("TC-29 160 KiB unsaved edit to visible Markdown", largeTimes);
        for (int n = 0; n < 10; ++n) {
            clickTab(L"sidebar-beta", b.id);
            clickTab(L"large.md", largeEditor.id);
        }
        require(until([&] { return hasPreviewText(L"large-edit-5") && previewText().find(L"live-19") == std::wstring::npos; }),
                "rapid tab changes discard stale previews");

        if (performance) {
            Sleep(1100); // Let canceled preview requests settle before the steady-state sample.
            const auto wallStart = GetTickCount64();
            const auto cpuStart = processTime(app.handle);
            Sleep(20000);
            const auto cpu = processTime(app.handle) - cpuStart;
            const auto wall = GetTickCount64() - wallStart;
            std::cout << "TC-29 idle 160 KiB sample_ms=" << wall << " sidebar_cpu_percent_one_core="
                      << static_cast<double>(cpu) / (static_cast<double>(wall) * 100.0) << " private_mib="
                      << static_cast<double>(privateBytes(app.handle)) / (1024.0 * 1024.0) << " before_preview_private_mib="
                      << static_cast<double>(memoryBefore) / (1024.0 * 1024.0) << std::endl;
        }

        require(key(largeEditor.id.hwnd, 'S', VK_CONTROL) && until([&] { return fileContains(largeFile, "large-edit-5"); }),
                "save only the isolated large fixture for cleanup");
        PostMessageW(largeEditor.id.hwnd, WM_CLOSE, 0, 0);
        require(until([&] { return !IsWindow(largeEditor.id.hwnd) && tabCount(list) == 2; }), "closed Markdown window leaves the group");
        const auto oversizeFile = document(runDir / L"docs", L"oversize.md", std::string(320 * 1024, 'x'));
        const auto oversize = awaitEditor(backend, editor, fixtures.start(editor, L"/n " + quote(oversizeFile), true).id);
        require(until([&] { return tabCount(list) == 3; }), "oversize fixture opens");
        clickTab(L"oversize.md", oversize.id);
        require(until([&] { return hasPreviewText(L"256 KiB"); }), "oversize input has explicit status instead of unbounded rendering");
        PostMessageW(oversize.id.hwnd, WM_CLOSE, 0, 0);
        require(until([&] { return !IsWindow(oversize.id.hwnd) && tabCount(list) == 2; }), "oversize fixture closes");
        passed("TC-29 large documents, rapid switching, idle resource measurement and size limit");

        clickTab(L"sidebar-beta", b.id);
        require(key(b.id.hwnd, 'S', VK_CONTROL) && until([&] { return fileContains(bFile, "live-19"); }), "save only the edited Markdown test document");
        PostMessageW(b.id.hwnd, WM_CLOSE, 0, 0);
        require(until([&] { return !IsWindow(b.id.hwnd) && !previewWindow() && sameFrame(frame(a.id.hwnd), normal); }),
                "closing the last Markdown tab restores full editing space for the remaining document");
        passed("TC-28 last Markdown tab closes its preview");
        return 0;
    }

    if (saveAs) {
        require(until([&] { return editorFocused(b.id); }), "test editor is ready to open Save As");
        const auto renamed = bFile.parent_path() / L"renamed-document.txt";
        const auto afterRename = saveTo(backend, b.id, list, renamed, "beta", "TC-02 same directory, renamed file");
        require(afterRename.find(renamed.filename().native()) != std::wstring::npos, "renamed filename appears in title");
        clickTab(renamed.filename().native(), b.id);
        const auto moved = runDir / L"另存为路径" / renamed.filename();
        const auto afterMove = saveTo(backend, b.id, list, moved, "beta", "TC-02 same filename, another directory");
        require(afterMove.find(moved.parent_path().filename().native()) != std::wstring::npos,
                "new directory from native caption appears in the updated tab");
        clickTab(afterMove, b.id);
        require(fileContains(bFile, "beta") && fileContains(renamed, "beta"), "earlier test files are preserved");
        passed("TC-02/12 native Save As rename and folder change retain one synchronized, clickable tab");
        return 0;
    }

    if (geometry) {
        const auto sidebarGrip = [&] {
            auto r = frame(panel);
            return POINT{r.left + r.width() / 2, r.top + pixels(12, GetDpiForWindow(panel))};
        };
        const auto alignedEditors = [&](Rect expected) {
            return sameFrame(frame(a.id.hwnd), expected) && sameFrame(frame(b.id.hwnd), expected);
        };
        const auto editor0 = frame(b.id.hwnd);
        auto start = sidebarGrip();
        require(drag(panel, start, {start.x + 120, start.y + 85}) && until([&] {
            const auto editor = frame(b.id.hwnd);
            const auto side = frame(panel);
            return editor.left > editor0.left + 60 && editor.top > editor0.top + 40 && alignedEditors(editor) &&
                   std::abs(side.right - editor.left) <= 3 && std::abs(side.top - editor.top) <= 3;
        }), "dragging the sidebar moves both editors");
        passed("TC-05 real sidebar drag moves the group");
        clickTab(L"sidebar-beta", b.id);
        const auto editor1 = frame(b.id.hwnd);
        start = captionPoint(b.id.hwnd, HTCAPTION);
        require(drag(b.id.hwnd, start, {start.x + 70, start.y + 110}) && until([&] {
            const auto editor = frame(b.id.hwnd);
            const auto side = frame(panel);
            return editor.left > editor1.left + 35 && editor.top > editor1.top + 50 && alignedEditors(editor) &&
                   std::abs(side.right - editor.left) <= 3 && std::abs(side.top - editor.top) <= 3;
        }), "dragging the active editor moves sidebar and other member");
        passed("TC-05 real active editor drag moves the group");

        const auto editor2 = frame(b.id.hwnd);
        RECT sizingFrame{};
        GetWindowRect(b.id.hwnd, &sizingFrame);
        const int grip = pixels(4, GetDpiForWindow(b.id.hwnd));
        start = {sizingFrame.right - grip, sizingFrame.bottom - grip};
        const auto resizedGroup = [&] {
            const auto editor = frame(b.id.hwnd);
            return editor.width() > editor2.width() + 60 && editor.height() > editor2.height() + 40 &&
                   alignedEditors(editor) && std::abs(frame(panel).bottom - editor.bottom) <= 3;
        };
        bool resized = drag(b.id.hwnd, start, {start.x + 130, start.y + 95}) && until(resizedGroup, 1100);
        if (!resized && GetForegroundWindow() == b.id.hwnd) {
            // The native Size command enters the same resize loop even if the cursor
            // cannot target the invisible adjustment border using WindowFromPoint.
            PostMessageW(b.id.hwnd, WM_SYSCOMMAND, SC_SIZE + WMSZ_BOTTOMRIGHT, 0);
            if (until([&] {
                GUITHREADINFO gui{};
                gui.cbSize = sizeof(gui);
                return GetGUIThreadInfo(b.id.thread, &gui) && (gui.flags & GUI_INMOVESIZE);
            }, 650)) {
                for (int i = 0; i < 18; ++i) {
                    key(b.id.hwnd, VK_RIGHT);
                    key(b.id.hwnd, VK_DOWN);
                }
                key(b.id.hwnd, VK_RETURN);
                resized = until(resizedGroup, 1100);
            }
        }
        if (resized) passed("TC-05 real active editor resize resizes the group");
        else std::cout << "FAIL TC-05 drive the native resize border" << std::endl;

        std::vector<Monitor> monitors;
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR, HDC, RECT* bounds, LPARAM context) -> BOOL {
            auto& screenOptions = *reinterpret_cast<std::vector<Monitor>*>(context);
            screenOptions.push_back(monitorAt(fromWin(*bounds)));
            return TRUE;
        }, reinterpret_cast<LPARAM>(&monitors));
        const auto second = std::ranges::find_if(monitors, [&](const Monitor& candidate) { return candidate.handle != monitor.handle; });
        if (second == monitors.end()) {
            std::cout << "SKIP TC-14 second monitor unavailable" << std::endl;
            return resized ? 0 : 1;
        }
        showRect("secondary screen", second->screen);
        showRect("secondary work", second->work);
        std::cout << "secondary DPI " << second->dpi << std::endl;
        start = sidebarGrip();
        const bool carried = drag(panel, start, {second->work.left + pixels(260, second->dpi), second->work.top + pixels(180, second->dpi)}) &&
                until([&] { return monitorOf(panel).handle == second->handle && monitorOf(a.id.hwnd).handle == second->handle &&
                                   monitorOf(b.id.hwnd).handle == second->handle; });
        if (!carried) {
            showRect("dragged sidebar", frame(panel));
            showRect("dragged editor", frame(b.id.hwnd));
        }
        require(carried, "drag group to other monitor");
        const int secondarySeam = second->work.left + pixels(200, second->dpi);
        const Rect secondaryBar{second->work.left, second->work.top, secondarySeam, second->work.bottom};
        const Rect secondaryEditor{secondarySeam, second->work.top, second->work.right, second->work.bottom};
        require(button(panel, maxButton) && until([&] { return sameFrame(frame(panel), secondaryBar) && alignedEditors(secondaryEditor); }),
                "secondary group fill uses its own work area and physical width");
        showRect("secondary sidebar", frame(panel));
        showRect("secondary editor", frame(b.id.hwnd));
        passed("TC-14 actual cross-monitor drag and full work-area layout on the secondary screen");
        return resized ? 0 : 1;
    }

    const Rect normal = frame(b.id.hwnd);
    const Rect normalSidebar = frame(panel);
    const int seam = monitor.work.left + pixels(200, monitor.dpi);
    const Rect filledSidebar{monitor.work.left, monitor.work.top, seam, monitor.work.bottom};
    const Rect filledEditor{seam, monitor.work.top, monitor.work.right, monitor.work.bottom};
    const auto aligned = [&](Rect side, Rect edit) {
        return sameFrame(frame(panel), side) && !IsZoomed(a.id.hwnd) && !IsZoomed(b.id.hwnd) &&
               sameFrame(frame(a.id.hwnd), edit) && sameFrame(frame(b.id.hwnd), edit);
    };
    const auto restore = [&] {
        require(button(panel, maxButton) && until([&] { return aligned(normalSidebar, normal); }), "restore exact floating geometry");
    };
    std::vector<std::uint64_t> nativeTimes;
    for (int i = 0; i < 20; ++i) {
        require(button(panel, maxButton) && until([&] { return aligned(filledSidebar, filledEditor); }, 1000),
                "sidebar maximize reaches both visible panes");
        restore();
    }
    passed("TC-06 20 sidebar maximize/restore cycles");
    for (int i = 0; i < 20; ++i) {
        // Keep distinct button clicks outside Windows' native double-click interval.
        if (i) Sleep(GetDoubleClickTime() + 40);
        clickTab(L"sidebar-beta", b.id);
        const auto hit = captionPoint(b.id.hwnd, HTMAXBUTTON);
        const auto start = GetTickCount64();
        const bool settled = click(b.id.hwnd, hit) && until([&] { return aligned(filledSidebar, filledEditor); }, 1000);
        if (!settled) {
            std::cout << "native click " << hit.x << ',' << hit.y << " iteration=" << i
                      << " editor_alive=" << IsWindow(b.id.hwnd) << " zoomed=" << IsZoomed(b.id.hwnd) << std::endl;
            showRect("native editor", frame(b.id.hwnd));
            showRect("native sidebar", frame(panel));
        }
        require(settled, "native caption maximize reaches both visible panes");
        nativeTimes.push_back(GetTickCount64() - start);
        if (!i) {
            showRect("actual sidebar", frame(panel));
            showRect("actual editor", frame(b.id.hwnd));
        }
        restore();
    }
    summarize("TC-07 native caption settle", nativeTimes);
    passed("TC-07/09 20 native caption cycles with sidebar restore");

    clickTab(L"sidebar-beta", b.id);
    require(click(b.id.hwnd, captionPoint(b.id.hwnd, HTCAPTION), 2) &&
            until([&] { return aligned(filledSidebar, filledEditor); }, 1000), "double-click native title bar");
    restore();
    clickTab(L"sidebar-beta", b.id);
    PostMessageW(b.id.hwnd, WM_SYSCOMMAND, SC_MAXIMIZE, 0);
    require(until([&] { return aligned(filledSidebar, filledEditor); }, 1000), "native system maximize command");
    passed("TC-08 real caption double-click and native SC_MAXIMIZE");

    if (record) {
        const auto screenFixture = fixtures.start(host, L"Sidebar Capture Backdrop");
        const auto backdrop = awaitWindow(L"SidebarFixture", screenFixture.id);
        ShowWindowAsync(backdrop, SW_MAXIMIZE);
        SetForegroundWindow(backdrop);
        require(until([&] { return GetForegroundWindow() == backdrop && !IsWindowVisible(panel) &&
                                   sameFrame(frame(backdrop), monitor.work); }), "isolated recording backdrop covers work area");
        {
            TestClip clip(runDir / L"maximize.avi", monitor.work, backdrop, {screenFixture.id, a.id.pid, b.id.pid, app.id});
            require(clip.sample(450), "record full work area in separate test application");
            DWORD_PTR allowed{};
            SendMessageTimeoutW(backdrop, WM_APP + 13, GetCurrentProcessId(), 0, SMTO_ABORTIFHUNG, 200, &allowed);
            SetForegroundWindow(b.id.hwnd);
            require(until([&] { return GetForegroundWindow() == b.id.hwnd && IsWindowVisible(panel); }), "foreground returns to editor for recording");
            restore();
            require(clip.sample(350), "record floating group layout");
            require(button(panel, maxButton) && clip.sample(500) && aligned(filledSidebar, filledEditor), "record sidebar maximize");
            require(button(panel, maxButton) && clip.sample(450) && aligned(normalSidebar, normal), "record sidebar restore");
            clickTab(L"sidebar-beta", b.id);
            require(click(b.id.hwnd, captionPoint(b.id.hwnd, HTMAXBUTTON)) && clip.sample(550) &&
                    aligned(filledSidebar, filledEditor), "record native maximize");
            restore();
            require(clip.sample(350), "record restored group");
            clickTab(L"sidebar-beta", b.id);
            require(click(b.id.hwnd, captionPoint(b.id.hwnd, HTCAPTION), 2) && clip.sample(550) &&
                    aligned(filledSidebar, filledEditor), "record native caption double-click");
            SetForegroundWindow(backdrop);
            require(until([&] { return GetForegroundWindow() == backdrop && !IsWindowVisible(panel); }) &&
                    clip.sample(450), "record return to unrelated full-width window");
        }
        PostMessageW(backdrop, WM_CLOSE, 0, 0);
        require(until([&] { return !IsWindow(backdrop) && IsWindowVisible(panel); }), "recording fixture closes");
        passed("maximize.avi includes sidebar and native maximize, restore, double-click and unrelated work area");
    }

    clickTab(L"sidebar-alpha", a.id);
    require(key(a.id.hwnd, VK_END, VK_CONTROL) && type(a.id, L"undo-alpha"), "type into active Scintilla without a second click");
    clickTab(L"sidebar-beta", b.id);
    require(key(b.id.hwnd, VK_END, VK_CONTROL) && type(b.id, L"keep-beta") && key(b.id.hwnd, 'S', VK_CONTROL) &&
            until([&] { return fileContains(bFile, "keep-beta"); }), "save input in independent second editor");
    std::vector<std::uint64_t> switchTimes;
    for (int i = 0; i < 100; ++i)
        switchTimes.push_back(i % 2 ? clickTab(L"sidebar-beta", b.id) : clickTab(L"sidebar-alpha", a.id));
    summarize("TC-03/25 click to actual Scintilla focus and active row", switchTimes);
    clickTab(L"sidebar-alpha", a.id);
    require(key(a.id.hwnd, 'Z', VK_CONTROL) && key(a.id.hwnd, 'S', VK_CONTROL) &&
            until([&] { return backend.title(a.id).find(L'*') == std::wstring::npos; }) &&
            !fileContains(aFile, "undo-alpha") && fileContains(bFile, "keep-beta"), "undo remains local to active editor");
    passed("TC-03 input, save, separate undo and 100 real row clicks");

    require(button(panel, minButton) && until([&] { return IsIconic(a.id.hwnd) && IsIconic(b.id.hwnd) && !IsWindowVisible(panel); }),
            "group minimize hides sidebar and minimizes both editors");
    Sleep(4300);
    require(IsIconic(a.id.hwnd) && IsIconic(b.id.hwnd), "calibration does not restore group");
    PostMessageW(b.id.hwnd, WM_SYSCOMMAND, SC_RESTORE, 0);
    require(until([&] { return IsWindowVisible(panel) && aligned(filledSidebar, filledEditor); }), "native member restore reopens group in fill mode");
    passed("TC-10 sidebar minimize, no background restore, native member restore");

    const auto other = fixtures.start(host, L"Sidebar Full Work Area Fixture");
    const HWND unrelated = awaitWindow(L"SidebarFixture", other.id);
    ShowWindowAsync(unrelated, SW_MAXIMIZE);
    SetForegroundWindow(unrelated);
    require(until([&] { return GetForegroundWindow() == unrelated && !IsWindowVisible(panel) &&
                               sameFrame(frame(unrelated), monitor.work); }), "unrelated window gets full work area and hides sidebar");
    require(monitorOf(unrelated).work == monitor.work, "system work area unchanged");
    PostMessageW(unrelated, WM_CLOSE, 0, 0);
    require(until([&] { return !IsWindow(unrelated) && IsWindowVisible(panel); }), "sidebar returns to foreground group");
    passed("TC-11/22 another Win32 application hides sidebar and uses entire unchanged work area");

    clickTab(L"sidebar-beta", b.id);
    require(key(b.id.hwnd, VK_END, VK_CONTROL) && type(b.id, L"discard-beta") && button(panel, closeButton),
            "close dirty editor with sidebar button");
    HWND dialog{};
    require(until([&] { dialog = backend.popup(b.id); return dialog && !IsWindowEnabled(b.id.hwnd); }), "native save confirmation present");
    require(tabCount(list) == 2 && GetForegroundWindow() == dialog, "dialog is not a tab and keeps foreground");
    require(key(dialog, VK_ESCAPE) && until([&] { return !IsWindow(dialog) && IsWindowEnabled(b.id.hwnd); }) &&
            tabCount(list) == 2, "cancel keeps editor and tab");
    Sleep(1050);
    require(button(panel, closeButton) && until([&] { dialog = backend.popup(b.id); return dialog != nullptr; }), "reopen native save dialog once");
    const auto discard = GetDlgItem(dialog, IDNO);
    RECT discardRect{};
    require(discard && GetWindowRect(discard, &discardRect) && click(discard, center(fromWin(discardRect))) &&
            until([&] { return !IsWindow(b.id.hwnd) && tabCount(list) == 1; }) &&
            !fileContains(bFile, "discard-beta"), "native discard closes only the intended fixture");
    passed("TC-04/12 native cancel retains tab, native discard removes it after destruction");

    constexpr auto unicodeTitle = L"验证😀.txt";
    const auto unicodeDoc = document(runDir / L"docs", unicodeTitle, "unicode title\r\n");
    const auto unicode = awaitEditor(backend, editor, fixtures.start(editor, L"/n " + quote(unicodeDoc), true).id);
    const auto untitled1 = awaitEditor(backend, editor, fixtures.start(editor, L"/n", true).id);
    const auto untitled2 = awaitEditor(backend, editor, fixtures.start(editor, L"/n", true).id);
    require(until([&] { return tabCount(list) == 4; }), "newly opened fixtures join automatically");
    const auto labelsReady = until([&] {
        const auto untitled = backend.title(untitled1.id);
        if (untitled != backend.title(untitled2.id)) return false;
        const auto visibleRows = rows(list);
        return std::ranges::find(visibleRows, untitled + L" [1]", &Row::title) != visibleRows.end() &&
               std::ranges::find(visibleRows, untitled + L" [2]", &Row::title) != visibleRows.end() &&
               std::ranges::any_of(visibleRows, [&](const Row& row) { return row.title.find(unicodeTitle) != std::wstring::npos; });
    });
    if (!labelsReady) {
        std::cout << "FAIL identical native captions and Unicode title did not reach accessible rows" << std::endl;
        for (const auto& row : rows(list)) std::cout << "row " << row.index << ' ' << utf8(row.title) << std::endl;
        std::cout << "untitled native " << utf8(backend.title(untitled1.id)) << " | " << utf8(backend.title(untitled2.id)) << std::endl;
        std::cout << "unicode native " << utf8(backend.title(unicode.id)) << std::endl;
    }
    PostMessageW(untitled1.id.hwnd, WM_CLOSE, 0, 0);
    PostMessageW(untitled2.id.hwnd, WM_CLOSE, 0, 0);
    require(until([&] { return !IsWindow(untitled1.id.hwnd) && !IsWindow(untitled2.id.hwnd) && tabCount(list) == 2; }),
            "two unmodified editors close natively and disappear from the list");
    passed("TC-01/04 new windows and native close");
    if (labelsReady) passed("TC-02 Unicode title and duplicate untitled labels");

    clickTab(L"sidebar-alpha", a.id);
    require(key(a.id.hwnd, VK_END, VK_CONTROL) && type(a.id, L"after-release"), "leave a dirty temporary document before exit");
    PostMessageW(panel, WM_CLOSE, 0, 0);
    require(until([&] { return !IsWindow(panel); }) && IsWindow(a.id.hwnd) && IsWindow(unicode.id.hwnd) &&
            sameFrame(frame(a.id.hwnd), originalA), "normal exit leaves both editors and restores original geometry");
    SetForegroundWindow(a.id.hwnd);
    require(until([&] { return editorFocused(a.id); }) && key(a.id.hwnd, 'S', VK_CONTROL) &&
            until([&] { return fileContains(aFile, "after-release"); }), "unsaved edit survives normal exit");
    passed("TC-16 normal release restores geometry and preserves unsaved text");

    const auto again = fixtures.start(sidebar, L"--portable --diagnostics --editor " + quote(editor));
    const auto panelAgain = awaitWindow(sideClass, again.id);
    require(until([&] { return IsWindowVisible(panelAgain) != FALSE; }), "sidebar reopens with persisted configuration");
    const auto duplicateInstance = fixtures.start(sidebar, L"--portable");
    require(WaitForSingleObject(duplicateInstance.handle, 1800) == WAIT_OBJECT_0 && IsWindow(panelAgain), "second instance exits");
    passed("TC-21 single instance and portable configuration reload");

    if (performance) {
        std::vector<Snapshot> extra;
        for (int i = 0; i < 18; ++i) {
            const auto doc = document(runDir / L"performance", (L"idle-" + std::to_wstring(i) + L".txt").c_str(), "idle\r\n");
            extra.push_back(awaitEditor(backend, editor, fixtures.start(editor, L"/n " + quote(doc), true).id));
        }
        const auto listAgain = GetDlgItem(panelAgain, listControl);
        require(until([&] { return tabCount(listAgain) == 20; }), "all 20 Notepad4 fixtures are registered");
        Sleep(1200);
        extra.push_back(a);
        extra.push_back(unicode);
        const auto sumEditor = [&](const auto measure) {
            std::uint64_t total = 0;
            for (const auto& member : extra) total += measure(fixtures.process(member.id.pid));
            return total;
        };
        const auto wall0 = GetTickCount64();
        const auto cpu0 = processTime(again.handle);
        const auto editorCpu0 = sumEditor(processTime);
        Sleep(60000);
        const auto wall = GetTickCount64() - wall0;
        const auto cpu = processTime(again.handle) - cpu0;
        const auto editorCpu = sumEditor(processTime) - editorCpu0;
        const auto cpuPercent = [wall](auto ticks) { return static_cast<double>(ticks) / (static_cast<double>(wall) * 100.0); };
        std::cout << "TC-25 20 windows idle_ms=" << wall << " cpu_percent_one_core="
                  << cpuPercent(cpu) << " sidebar_private_mib=" << static_cast<double>(privateBytes(again.handle)) / (1024.0 * 1024.0)
                  << " notepad4_total_cpu_percent_one_core=" << cpuPercent(editorCpu)
                  << " notepad4_total_private_mib=" << static_cast<double>(sumEditor(privateBytes)) / (1024.0 * 1024.0) << std::endl;
    }

    SetForegroundWindow(a.id.hwnd);
    require(until([&] { return editorFocused(a.id); }) && type(a.id, L"after-crash"), "leave isolated unsaved text before Sidebar is terminated");
    require(TerminateProcess(again.handle, 0) && WaitForSingleObject(again.handle, 2000) == WAIT_OBJECT_0 &&
            IsWindowVisible(a.id.hwnd) && IsWindowVisible(unicode.id.hwnd) && !GetWindow(a.id.hwnd, GW_OWNER) &&
            !(GetWindowLongPtrW(a.id.hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) && key(a.id.hwnd, 'S', VK_CONTROL) &&
            until([&] { return fileContains(aFile, "after-crash"); }), "crash loses only Sidebar; editor remains accessible and saves normally");
    passed("TC-17 only test Sidebar is terminated; original editors and unsaved text survive");
    return labelsReady ? 0 : 1;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    const bool anchors = argc > 1 && std::wstring_view(argv[1]) == L"--markdown-anchors";
    const bool mermaid = argc > 1 && std::wstring_view(argv[1]) == L"--markdown-mermaid";
    const bool table = argc > 1 && std::wstring_view(argv[1]) == L"--markdown-table";
    const bool previewOnly = anchors || mermaid || table;
    if (anchors ? argc != 4 && argc != 7 : mermaid ? argc != 4 && argc != 5 : !previewOnly && argc < 5) return 2;
    if (table && argc != 4) return 2;
    bool performance = false, record = false, geometry = false, saveAs = false, markdown = false, trayThemeLinks = false;
    bool wrappedTabs = false;
    for (int i = 5; !previewOnly && i < argc; ++i) {
        const std::wstring_view option(argv[i]);
        if (option == L"--performance") performance = true;
        else if (option == L"--record") record = true;
        else if (option == L"--geometry") geometry = true;
        else if (option == L"--save-as") saveAs = true;
        else if (option == L"--markdown") markdown = true;
        else if (option == L"--tray-theme-links") trayThemeLinks = true;
        else if (option == L"--tab-labels") wrappedTabs = true;
        else return 2;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    OleInitialize(nullptr);
    int result = 1;
    try {
        if (previewOnly) {
            const auto source = fs::absolute(argv[2]).make_preferred();
            const auto runDir = fs::absolute(argv[3]).make_preferred();
            if (table) result = runMarkdownPreview(source, runDir, PreviewFixture::Table);
            else if (mermaid) result = runMarkdownPreview(source, runDir, PreviewFixture::Mermaid,
                                                          argc == 5 ? fs::absolute(argv[4]) : fs::path{});
            else result = argc == 4 ? runMarkdownPreview(source, runDir) :
                runMarkdownPreview(source, runDir, PreviewFixture::Anchors, fs::absolute(argv[4]), argv[5], argv[6]);
        } else {
            result = run(fs::absolute(argv[1]).make_preferred(), fs::absolute(argv[2]).make_preferred(),
                         fs::absolute(argv[3]).make_preferred(), fs::absolute(argv[4]).make_preferred(),
                         performance, record, geometry, saveAs, markdown, trayThemeLinks, wrappedTabs);
        }
    } catch (const std::exception& error) {
        std::cout << "FAIL " << error.what() << std::endl;
    }
    OleUninitialize();
    return result;
}
