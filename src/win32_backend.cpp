#include "win32_backend.h"
#include "markdown.h"

#include <dwmapi.h>
#include <shellscalingapi.h>

#include <array>
#include <memory>

namespace sidebar {
namespace {

struct HandleCloser { void operator()(HANDLE h) const { CloseHandle(h); } };
using Handle = std::unique_ptr<void, HandleCloser>;

DWORD integrity(HANDLE process) {
    HANDLE raw{};
    if (!OpenProcessToken(process, TOKEN_QUERY, &raw)) return 0;
    const Handle token(raw);
    alignas(TOKEN_MANDATORY_LABEL) std::array<BYTE, sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE> data{};
    DWORD bytes{};
    if (!GetTokenInformation(token.get(), TokenIntegrityLevel, data.data(), static_cast<DWORD>(data.size()), &bytes))
        return 0;
    const auto sid = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(data.data())->Label.Sid;
    return *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1u);
}

std::uint64_t started(HANDLE process) {
    FILETIME create{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(process, &create, &exit, &kernel, &user)) return 0;
    return (static_cast<std::uint64_t>(create.dwHighDateTime) << 32) | create.dwLowDateTime;
}

std::wstring imagePath(HANDLE process) {
    std::wstring image(32768, L'\0');
    DWORD length = static_cast<DWORD>(image.size());
    if (!QueryFullProcessImageNameW(process, 0, image.data(), &length)) return {};
    image.resize(length);
    return image;
}

bool onCurrentDesktop(HWND window) {
    if (!IsWindowVisible(window)) return false;
    DWORD cloaked{};
    const auto hr = DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    return FAILED(hr) || cloaked == 0;
}

bool topLevel(HWND window) {
    return GetAncestor(window, GA_ROOT) == window && !GetWindow(window, GW_OWNER) &&
           !(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW);
}

bool normalFrameStyle(HWND window) {
    const auto style = GetWindowLongPtrW(window, GWL_STYLE);
    return (style & WS_CAPTION) == WS_CAPTION && (style & WS_THICKFRAME) &&
           !(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST);
}

std::optional<Observation> readWindow(HWND window) {
    RECT outer{}, frame{};
    if (!GetWindowRect(window, &outer)) return std::nullopt;
    const bool iconic = IsIconic(window) != FALSE;
    if (iconic || FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) ||
        frame.right <= frame.left || frame.bottom <= frame.top) frame = outer;
    return Observation{fromWin(outer), fromWin(frame), iconic, IsZoomed(window) != FALSE,
                       !IsWindowEnabled(window), IsHungAppWindow(window) != FALSE, normalFrameStyle(window)};
}

Monitor monitorInfo(HMONITOR monitor) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) {
        RECT fallback{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &fallback, 0);
        if (IsRectEmpty(&fallback)) fallback = {0, 0, 1024, 768};
        return {nullptr, fromWin(fallback), fromWin(fallback), 96, {}};
    }
    UINT dpi = 96, vertical = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi, &vertical);
    return {monitor, fromWin(info.rcMonitor), fromWin(info.rcWork), dpi, info.szDevice};
}

bool movable(const std::optional<Observation>& state) {
    return state && state->canLayout && !state->blocked && !state->hung;
}

} // namespace

Rect fromWin(RECT rect) { return {rect.left, rect.top, rect.right, rect.bottom}; }
RECT toWin(Rect rect) { return {rect.left, rect.top, rect.right, rect.bottom}; }

bool samePath(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE)
           == CSTR_EQUAL;
}

Monitor monitorAt(Rect rect) {
    const auto screen = toWin(rect);
    return monitorInfo(MonitorFromRect(&screen, MONITOR_DEFAULTTONEAREST));
}

Monitor monitorOf(HWND window) {
    return monitorInfo(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY));
}

Win32Backend::Win32Backend(std::wstring windowClass)
    : class_(std::move(windowClass)), integrity_(integrity(GetCurrentProcess())) {}

bool Win32Backend::candidateClass(HWND window) const {
    wchar_t cls[256]{};
    return GetClassNameW(window, cls, static_cast<int>(std::size(cls))) && class_ == cls;
}

Discovery Win32Backend::discover(std::wstring_view path) const {
    Discovery out;
    struct Args { const Win32Backend& self; std::wstring_view path; Discovery& out; } args{*this, path, out};
    EnumWindows([](HWND window, LPARAM value) -> BOOL {
        const auto& [self, wanted, result] = *reinterpret_cast<const Args*>(value);
        if (!self.candidateClass(window) || !topLevel(window) || !onCurrentDesktop(window)) return TRUE;
        DWORD pid{};
        const auto thread = GetWindowThreadProcessId(window, &pid);
        if (!thread || pid == GetCurrentProcessId()) return TRUE;
        const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        auto image = process ? imagePath(process.get()) : std::wstring{};
        if (image.empty()) {
            result.inaccessible = true;
            return TRUE;
        }
        if (!wanted.empty() && !samePath(image, wanted)) return TRUE;
        if (wanted.empty()) {
            const auto name = std::wstring_view(image).substr(image.find_last_of(L"\\/") + 1);
            if (!samePath(name, L"Notepad4.exe")) return TRUE;
        }
        const auto level = integrity(process.get());
        if (!level || level > self.integrity_) {
            result.inaccessible = true;
            return TRUE;
        }
        const WindowId id{window, pid, thread, started(process.get())};
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (!id.started || !GetWindowPlacement(window, &placement)) return TRUE;
        const auto state = readWindow(window);
        if (state && self.matches(id)) result.windows.push_back({id, std::move(image), placement, *state});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&args));
    return out;
}

bool Win32Backend::matches(const WindowId& id) const {
    DWORD pid{};
    if (!id.started || GetWindowThreadProcessId(id.hwnd, &pid) != id.thread || pid != id.pid ||
        !candidateClass(id.hwnd) || !topLevel(id.hwnd)) return false;
    const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id.pid));
    return process && started(process.get()) == id.started;
}

std::optional<Observation> Win32Backend::observe(const WindowId& id) const {
    if (!matches(id) || !onCurrentDesktop(id.hwnd)) return std::nullopt;
    return readWindow(id.hwnd);
}

std::wstring Win32Backend::title(const WindowId& id) const {
    if (!matches(id)) return {};
    // GetWindowTextW reads the system-maintained top-level caption across processes.
    wchar_t caption[2048]{};
    GetWindowTextW(id.hwnd, caption, static_cast<int>(std::size(caption)));
    return caption;
}

bool Win32Backend::editorMatches(HWND editor, const WindowId& id) {
    DWORD pid{};
    wchar_t cls[32]{};
    return editor && GetWindowThreadProcessId(editor, &pid) == id.thread && pid == id.pid &&
           GetAncestor(editor, GA_PARENT) == id.hwnd && IsWindowUnicode(editor) &&
           GetClassNameW(editor, cls, static_cast<int>(std::size(cls))) && std::wstring_view(cls) == L"Scintilla";
}

bool Win32Backend::queryEditorBackground(const WindowId& id, SENDASYNCPROC reply, ULONG_PTR token) const {
    if (!matches(id) || IsHungAppWindow(id.hwnd)) return false;
    const auto editor = FindWindowExW(id.hwnd, nullptr, L"Scintilla", nullptr);
    constexpr UINT sciStyleGetBack = 2482;
    constexpr WPARAM styleDefault = 0; // Notepad4's Scintilla fork defines STYLE_DEFAULT as 0.
    return editorMatches(editor, id) && SendMessageCallbackW(editor, sciStyleGetBack, styleDefault, 0, reply, token);
}

MarkdownText Win32Backend::markdownText(const MarkdownSource& source, std::stop_token canceled) const {
    const auto& main = source.window;
    const auto current = [&] {
        if (canceled.stop_requested() || GetForegroundWindow() != main.hwnd || !IsWindowEnabled(main.hwnd) || menuOpen(main.hwnd))
            return false;
        const auto caption = title(main);
        return !source.document.empty() && markdownDocument(caption) == source.document;
    };
    if (!current()) return {TextStatus::Skipped, {}};
    const HWND editor = FindWindowExW(main.hwnd, nullptr, L"Scintilla", nullptr);
    if (!editorMatches(editor, main) || IsHungAppWindow(main.hwnd)) return {TextStatus::Unavailable, {}};

    constexpr UINT flags = SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT;
    constexpr UINT sciGetLength = 2006; // Document length in bytes. Scalar reply only.
    DWORD_PTR byteCount{};
    if (canceled.stop_requested()) return {TextStatus::Skipped, {}};
    if (!SendMessageTimeoutW(editor, sciGetLength, 0, 0, flags, 75, &byteCount)) return {TextStatus::Unavailable, {}};
    if (byteCount > markdownByteLimit) return {TextStatus::TooLarge, {}};
    if (!current() || !editorMatches(editor, main)) return {TextStatus::Skipped, {}};

    // Room for characters inserted between the two messages and for the terminator.
    std::wstring text(std::min<std::size_t>(byteCount + 257, markdownByteLimit + 2), L'\0');
    DWORD_PTR chars{};
    if (canceled.stop_requested()) return {TextStatus::Skipped, {}};
    if (!SendMessageTimeoutW(editor, WM_GETTEXT, text.size(), reinterpret_cast<LPARAM>(text.data()), flags, 75, &chars))
        return {TextStatus::Unavailable, {}};
    if (!current() || !editorMatches(editor, main) || chars >= text.size() - 1) return {TextStatus::Skipped, {}};
    if (chars > markdownByteLimit) return {TextStatus::TooLarge, {}};
    text.resize(chars);
    if (text.find(L'\0') != text.npos) return {TextStatus::Unavailable, {}};
    return {TextStatus::Ready, std::move(text)};
}

HWND Win32Backend::rootOwner(HWND window) const { return window ? GetAncestor(window, GA_ROOTOWNER) : nullptr; }

HWND Win32Backend::popup(const WindowId& id) const {
    if (!observe(id)) return nullptr;
    const auto usable = [&](HWND window) {
        DWORD pid{};
        GetWindowThreadProcessId(window, &pid);
        return window && window != id.hwnd && pid == id.pid && rootOwner(window) == id.hwnd &&
               onCurrentDesktop(window) && IsWindowEnabled(window) && !IsHungAppWindow(window);
    };
    auto dialog = GetLastActivePopup(id.hwnd);
    if (usable(dialog)) return dialog;
    if (IsWindowEnabled(id.hwnd)) return nullptr;
    dialog = nullptr;
    struct Search { const decltype(usable)& test; HWND& result; } search{usable, dialog};
    EnumWindows([](HWND window, LPARAM context) -> BOOL {
        auto& [test, result] = *reinterpret_cast<Search*>(context);
        if (!test(window)) return TRUE;
        result = window;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    return dialog;
}

bool Win32Backend::menuOpen(HWND foreground) const {
    const DWORD thread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    return thread && GetGUIThreadInfo(thread, &info) &&
           (info.flags & (GUI_INMENUMODE | GUI_SYSTEMMENUMODE | GUI_POPUPMENUMODE));
}

bool Win32Backend::move(const WindowId& id, Rect visible) const {
    const auto state = observe(id);
    if (!movable(state) || state->iconic || state->zoomed) return false;
    const Rect outer = outerFor(visible, frameInsets(state->outer, state->visible));
    return SetWindowPos(id.hwnd, nullptr, outer.left, outer.top, outer.width(), outer.height(),
                        SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS) != FALSE;
}

bool Win32Backend::normalize(const WindowId& id) const {
    const auto state = observe(id);
    if (!movable(state)) return false;
    if (!state->iconic && !state->zoomed) return true;
    return ShowWindowAsync(id.hwnd, SW_SHOWNOACTIVATE) != FALSE;
}

bool Win32Backend::minimize(const WindowId& id) const {
    const auto state = observe(id);
    return state && !state->blocked && !state->hung &&
           (state->iconic || ShowWindowAsync(id.hwnd, SW_SHOWMINNOACTIVE) != FALSE);
}

bool Win32Backend::activate(const WindowId& id) const {
    const auto state = observe(id);
    if (!state || state->hung || state->iconic) return false;
    const HWND dialog = popup(id);
    if (!dialog && state->blocked) return false;
    const HWND target = dialog ? dialog : id.hwnd;
    return GetForegroundWindow() == target || SetForegroundWindow(target) != FALSE;
}

void Win32Backend::flash(const WindowId& id) const {
    if (!observe(id)) return;
    FLASHWINFO info{sizeof(info), id.hwnd, FLASHW_TRAY, 2, 0};
    FlashWindowEx(&info);
}

bool Win32Backend::close(const WindowId& id) const {
    const auto state = observe(id);
    return state && !state->blocked && !state->hung && !menuOpen(id.hwnd) &&
           PostMessageW(id.hwnd, WM_CLOSE, 0, 0) != FALSE;
}

Rect Win32Backend::originalNormal(const Snapshot& original) const {
    if (!original.state.iconic && !original.state.zoomed) return original.state.outer;
    const Rect normal = fromWin(original.placement.rcNormalPosition);
    const auto monitor = monitorAt(normal);
    return placementToScreen(normal, monitor.screen, monitor.work);
}

bool Win32Backend::restore(const Snapshot& original) const {
    const auto state = observe(original.id);
    if (!movable(state) || menuOpen(original.id.hwnd)) return false;
    auto placement = original.placement;
    placement.flags = WPF_ASYNCWINDOWPLACEMENT;
    const bool foreground = GetForegroundWindow() == original.id.hwnd;
    if (original.state.iconic) placement.showCmd = SW_SHOWMINNOACTIVE;
    else if (original.state.zoomed && foreground) placement.showCmd = SW_SHOWMAXIMIZED;
    else placement.showCmd = SW_SHOWNOACTIVATE;
    return SetWindowPlacement(original.id.hwnd, &placement) != FALSE;
}

bool Win32Backend::restored(const Snapshot& original) const {
    const auto state = observe(original.id);
    if (!state) return false;
    if (original.state.iconic) return state->iconic;
    if (original.state.zoomed && state->zoomed) return true;
    return !state->iconic && !state->zoomed && sameFrame(state->outer, originalNormal(original));
}

thread_local WinEventObserver* WinEventObserver::current_ = nullptr;

WinEventObserver::~WinEventObserver() { stop(); }

bool WinEventObserver::start(HWND recipient, UINT message) {
    recipient_ = recipient;
    message_ = message;
    current_ = this;
    bool all = true;
    for (const auto& [first, last] : {std::pair<DWORD, DWORD>{EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MINIMIZEEND},
                                    {EVENT_OBJECT_CREATE, EVENT_OBJECT_HIDE},
                                    {EVENT_OBJECT_STATECHANGE, EVENT_OBJECT_NAMECHANGE},
                                    {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED}}) {
        const auto hook = SetWinEventHook(first, last, nullptr, event, 0, 0,
                                           WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (hook) hooks_.push_back(hook);
        else all = false;
    }
    return all;
}

void WinEventObserver::stop() {
    for (const auto hook : hooks_) UnhookWinEvent(hook);
    hooks_.clear();
    queue_.clear();
    if (current_ == this) current_ = nullptr;
}

std::vector<WindowEvent> WinEventObserver::take() {
    std::vector<WindowEvent> events;
    events.swap(queue_);
    notified_ = false;
    return events;
}

void CALLBACK WinEventObserver::event(HWINEVENTHOOK, DWORD type, HWND window, LONG object, LONG child,
                                      DWORD thread, DWORD at) {
    auto* const observer = current_;
    const bool menu = type == EVENT_SYSTEM_MENUEND && (object == OBJID_MENU || object == OBJID_SYSMENU);
    if (!observer || !window || (object != OBJID_WINDOW && !menu) || child != CHILDID_SELF) return;
    switch (type) {
    case EVENT_SYSTEM_FOREGROUND: case EVENT_SYSTEM_MOVESIZESTART: case EVENT_SYSTEM_MOVESIZEEND:
    case EVENT_SYSTEM_MINIMIZESTART: case EVENT_SYSTEM_MINIMIZEEND: case EVENT_SYSTEM_MENUEND:
    case EVENT_OBJECT_CREATE: case EVENT_OBJECT_DESTROY: case EVENT_OBJECT_SHOW: case EVENT_OBJECT_HIDE:
    case EVENT_OBJECT_STATECHANGE: case EVENT_OBJECT_LOCATIONCHANGE: case EVENT_OBJECT_NAMECHANGE:
    case EVENT_OBJECT_CLOAKED: case EVENT_OBJECT_UNCLOAKED:
        if (observer->queue_.size() > 1024 && type == EVENT_OBJECT_LOCATIONCHANGE) return;
        observer->queue_.push_back({type, window, thread, at});
        if (!observer->notified_) observer->notified_ = PostMessageW(observer->recipient_, observer->message_, 0, 0) != FALSE;
        break;
    }
}

} // namespace sidebar
