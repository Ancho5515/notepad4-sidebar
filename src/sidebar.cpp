#include "group.h"
#include "preview.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <windowsx.h>

#include <memory>

namespace sidebar {
namespace {

constexpr wchar_t appName[] = L"Notepad4 Sidebar";
constexpr wchar_t windowClass[] = L"Notepad4Sidebar.Window";
constexpr wchar_t instanceName[] = L"Local\\Notepad4Sidebar.Instance";
constexpr UINT eventsMessage = WM_APP + 1, trayMessage = WM_APP + 2, setupMessage = WM_APP + 3,
               presentMessage = WM_APP + 4, displayMessage = WM_APP + 5, previewMessage = WM_APP + 6;
constexpr UINT_PTR tickTimer = 1, scanTimer = 2;
enum Command : UINT {
    Maximize = 101, Minimize, Options, TabList, CloseTab, Refresh, ChooseEditor,
    Wider, Narrower, Pause, DetachTab, DetachAll, Present, Quit, Markdown, PathChoice = 1000
};

class SidebarWindow {
public:
    SidebarWindow(std::filesystem::path directory, Settings settings, bool diagnostics)
        : directory_(std::move(directory)), group_(std::move(settings), log_) {
        if (diagnostics && !log_.open(directory_)) group_.notice(L"无法写入诊断日志。");
    }
    HWND create(HINSTANCE instance);

private:
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l);
    LRESULT message(UINT message, WPARAM w, LPARAM l);
    void createControls();
    void refreshFont();
    void placeControls();
    void render();
    void wake();
    void step();
    void command(UINT id, std::uint64_t tab = 0);
    void pickEditor();
    void menu(POINT point, bool rowMenu, std::uint64_t tab = 0);
    void installTray();
    void present();
    bool ownForeground() const;
    std::uint64_t rowKey(int index) const;

    HWND window_{}, title_{}, max_{}, min_{}, options_{}, markdown_{}, list_{}, close_{}, status_{};
    HFONT font_{};
    UINT taskbarCreated_{};
    NOTIFYICONDATAW tray_{};
    std::filesystem::path directory_;
    Diagnostics log_;
    GroupController group_;
    WinEventObserver observer_;
    PreviewWindow preview_;
    std::vector<Tab> rows_;
    std::wstring currentStatus_;
    std::uint64_t hideAt_ = 0;
    HWND layerAnchor_{};
    bool openMenu_ = false, dragging_ = false, timerArmed_ = false;
    bool hookFailed_ = false, trayFailed_ = false, saveFailed_ = false;
};

HWND SidebarWindow::create(HINSTANCE instance) {
    const WNDCLASSEXW wc{sizeof(wc), 0, procedure, 0, 0, instance, LoadIconW(nullptr, IDI_APPLICATION),
                         LoadCursorW(nullptr, IDC_ARROW), GetSysColorBrush(COLOR_BTNFACE), nullptr,
                         windowClass, nullptr};
    if (!RegisterClassExW(&wc)) return nullptr;
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const UINT dpi = GetDpiForSystem();
    return CreateWindowExW(WS_EX_TOOLWINDOW, windowClass, appName, WS_POPUP | WS_CLIPCHILDREN,
                           work.left + pixels(24, dpi), work.top + pixels(28, dpi),
                           pixels(group_.settings().width, dpi), pixels(430, dpi),
                           nullptr, nullptr, instance, this);
}

LRESULT CALLBACK SidebarWindow::procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_NCCREATE) {
        const auto create = reinterpret_cast<const CREATESTRUCTW*>(l);
        auto* self = static_cast<SidebarWindow*>(create->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    const auto self = reinterpret_cast<SidebarWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->message(message, w, l) : DefWindowProcW(window, message, w, l);
}

void SidebarWindow::createControls() {
    const auto child = [&](const wchar_t* cls, const wchar_t* label, DWORD style, UINT id = 0, DWORD ex = 0) {
        return CreateWindowExW(ex, cls, label, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
                               reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), nullptr, nullptr);
    };
    title_ = child(WC_STATICW, appName, SS_LEFT | SS_NOPREFIX);
    max_ = child(WC_BUTTONW, L"最大化", WS_TABSTOP, Maximize);
    min_ = child(WC_BUTTONW, L"最小化", WS_TABSTOP, Minimize);
    options_ = child(WC_BUTTONW, L"菜单", WS_TABSTOP, Options);
    markdown_ = child(WC_BUTTONW, L"Markdown 预览", BS_AUTOCHECKBOX | WS_TABSTOP, Markdown);
    list_ = child(WC_LISTVIEWW, L"文档标签", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                  LVS_NOCOLUMNHEADER, TabList, WS_EX_CLIENTEDGE);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    LVCOLUMNW column{};
    column.mask = LVCF_WIDTH;
    column.cx = 100;
    ListView_InsertColumn(list_, 0, &column);
    close_ = child(WC_BUTTONW, L"关闭当前标签", WS_TABSTOP, CloseTab);
    status_ = child(WC_STATICW, L"", SS_LEFT | SS_NOPREFIX);
    refreshFont();
    placeControls();
}

void SidebarWindow::refreshFont() {
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    if (!SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, GetDpiForWindow(window_))) return;
    const auto font = CreateFontIndirectW(&metrics.lfMessageFont);
    if (!font) return;
    for (const auto control : {title_, max_, min_, options_, markdown_, list_, close_, status_}) {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    if (font_) DeleteObject(font_);
    font_ = font;
}

void SidebarWindow::placeControls() {
    if (!list_) return;
    RECT client{};
    GetClientRect(window_, &client);
    const auto dpi = GetDpiForWindow(window_);
    const auto dip = [dpi](int n) { return pixels(n, dpi); };
    const int pad = dip(5), gap = dip(3), height = dip(27);
    const int width = std::max(0, static_cast<int>(client.right) - 2 * pad);
    const int columns = std::max(0, (width - 2 * gap) / 3);
    const int listTop = dip(91), listBottom = std::max(listTop, static_cast<int>(client.bottom) - dip(78));
    MoveWindow(title_, pad, dip(7), width, dip(20), TRUE);
    MoveWindow(max_, pad, dip(31), columns, height, TRUE);
    MoveWindow(min_, pad + columns + gap, dip(31), columns, height, TRUE);
    MoveWindow(options_, pad + 2 * (columns + gap), dip(31), std::max(0, width - 2 * (columns + gap)), height, TRUE);
    MoveWindow(markdown_, pad + dip(2), dip(62), std::max(0, width - dip(2)), dip(25), TRUE);
    MoveWindow(list_, pad, listTop, width, listBottom - listTop, TRUE);
    const int scrollbar = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
    ListView_SetColumnWidth(list_, 0, std::max(0, width - scrollbar - dip(4)));
    MoveWindow(close_, pad, listBottom + pad, width, height, TRUE);
    MoveWindow(status_, pad, listBottom + pad + height + gap, width, dip(42), TRUE);
}

void SidebarWindow::render() {
    const auto rows = group_.tabs();
    if (rows_ != rows) {
        const int previousTop = ListView_GetTopIndex(list_);
        SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(list_);
        rows_ = rows;
        for (int index = 0; index < static_cast<int>(rows_.size()); ++index) {
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = index;
            item.pszText = rows_[index].label.data();
            ListView_InsertItem(list_, &item);
        }
        if (previousTop > 0 && previousTop < static_cast<int>(rows_.size())) {
            ListView_EnsureVisible(list_, previousTop, FALSE);
        }
        SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list_, nullptr, TRUE);
    }
    const auto selected = std::ranges::find(rows_, group_.active(), &Tab::key);
    const int actual = selected == rows_.end() ? -1 : static_cast<int>(selected - rows_.begin());
    const int old = ListView_GetNextItem(list_, -1, LVNI_SELECTED);
    if (old != actual) {
        if (old >= 0) ListView_SetItemState(list_, old, 0, LVIS_SELECTED);
        if (actual >= 0) {
            ListView_SetItemState(list_, actual, LVIS_SELECTED, LVIS_SELECTED);
            ListView_EnsureVisible(list_, actual, FALSE);
        }
    }
    SetWindowTextW(max_, group_.filled() ? L"还原" : L"最大化");
    const BOOL groupControls = !group_.paused() && !group_.minimized() && group_.hasAvailable();
    EnableWindow(max_, groupControls);
    EnableWindow(min_, groupControls);
    EnableWindow(markdown_, !group_.paused());
    EnableWindow(close_, actual >= 0);
    auto status = group_.status();
    if (status.empty() && hookFailed_) status = L"部分窗口事件不可用，可手动刷新。";
    if (status.empty() && saveFailed_) status = L"无法保存设置，请检查配置目录。";
    if (status.empty() && trayFailed_) status = L"托盘图标不可用，可用任务栏恢复编辑器。";
    if (status != currentStatus_) {
        SetWindowTextW(status_, status.c_str());
        currentStatus_ = std::move(status);
    }
    if (!dragging_) {
        if (const auto target = group_.sidebarRect()) {
            RECT rect{};
            GetWindowRect(window_, &rect);
            if (fromWin(rect) != *target) {
                SetWindowPos(window_, nullptr, target->left, target->top, target->width(), target->height(),
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
    }
    const bool own = ownForeground() || openMenu_ || dragging_;
    const bool nearGroup = group_.hasForeground() && !group_.minimized();
    const auto now = GetTickCount64();
    if ((own || nearGroup) && !group_.exiting() && !group_.minimized()) {
        hideAt_ = 0;
        const HWND foreground = GetForegroundWindow();
        if (nearGroup && !own && !group_.foregroundIsPopup() && foreground != layerAnchor_) {
            // Keep the tool immediately below the active editor and its owned windows.
            // A topmost predecessor would change our window band, so use the ordinary top instead.
            const HWND after = (GetWindowLongPtrW(foreground, GWL_EXSTYLE) & WS_EX_TOPMOST) ? HWND_TOP : foreground;
            if (SetWindowPos(window_, after, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW)) layerAnchor_ = foreground;
        }
        if (!IsWindowVisible(window_)) ShowWindow(window_, SW_SHOWNOACTIVATE);
    } else {
        layerAnchor_ = nullptr;
        if (IsWindowVisible(window_)) {
            if (group_.minimized() || group_.exiting() || (hideAt_ && now >= hideAt_)) {
                ShowWindow(window_, SW_HIDE);
                hideAt_ = 0;
            } else if (!hideAt_) hideAt_ = now + 140;
        }
    }
    if (!openMenu_ && !dragging_ && (own || nearGroup) && !group_.foregroundIsPopup()) {
        if (const auto pane = group_.markdownPane()) {
            preview_.show(*pane);
            return;
        }
    }
    preview_.hide();
}

bool SidebarWindow::ownForeground() const {
    const auto foreground = GetForegroundWindow();
    return foreground && GetAncestor(foreground, GA_ROOTOWNER) == window_;
}

void SidebarWindow::wake() {
    if (!timerArmed_) timerArmed_ = SetTimer(window_, tickTimer, 40, nullptr) != 0;
}

void SidebarWindow::step() {
    group_.events(observer_.take());
    group_.tick();
    if (group_.takeSettingsChange()) saveFailed_ = !saveSettings(directory_, group_.settings());
    if (group_.exiting() && group_.releaseDone()) {
        if (group_.releaseFailures()) {
            MessageBoxW(window_, L"部分窗口无法恢复原位置。所有文档仍由 Notepad4 管理。",
                        appName, MB_OK | MB_ICONINFORMATION);
        }
        DestroyWindow(window_);
        return;
    }
    render();
    if (group_.busy() || hideAt_) wake();
    else if (timerArmed_) {
        KillTimer(window_, tickTimer);
        timerArmed_ = false;
    }
}

std::uint64_t SidebarWindow::rowKey(int index) const {
    return index >= 0 && index < static_cast<int>(rows_.size()) ? rows_[index].key : 0;
}

void SidebarWindow::pickEditor() {
    std::wstring file(32768, L'\0');
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window_;
    dialog.lpstrFilter = L"Notepad4 (Notepad4.exe)\0Notepad4.exe\0可执行文件 (*.exe)\0*.exe\0";
    dialog.lpstrFile = file.data();
    dialog.nMaxFile = static_cast<DWORD>(file.size());
    dialog.lpstrTitle = L"选择原版 Notepad4 可执行文件";
    dialog.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
    openMenu_ = true;
    preview_.hide();
    if (GetOpenFileNameW(&dialog)) {
        file.resize(wcslen(file.c_str()));
        group_.chooseEditor(std::move(file));
    }
    openMenu_ = false;
}

void SidebarWindow::menu(POINT point, bool rowMenu, std::uint64_t tab) {
    if (openMenu_ || group_.exiting()) return;
    const HMENU popup = CreatePopupMenu();
    if (!popup) return;
    const auto entry = [&](UINT id, const wchar_t* name, bool enabled = true) {
        AppendMenuW(popup, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), id, name);
    };
    std::vector<std::wstring> choices = group_.choices();
    if (rowMenu) {
        entry(CloseTab, L"关闭标签");
        entry(DetachTab, L"解除此窗口管理");
    } else {
        entry(Present, L"显示 / 恢复");
        entry(Refresh, L"刷新窗口");
        entry(ChooseEditor, L"选择 Notepad4…");
        for (UINT i = 0; i < choices.size(); ++i) entry(PathChoice + i, choices[i].c_str());
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        const int width = group_.settings().width;
        entry(Wider, L"加宽侧栏 20 DIP", width < 360);
        entry(Narrower, L"缩窄侧栏 20 DIP", width > 140);
        entry(Pause, group_.paused() ? L"继续管理" : L"暂停管理");
        entry(DetachAll, L"解除整组管理", group_.hasAvailable());
        entry(Quit, L"解除管理并退出");
    }
    openMenu_ = true;
    preview_.hide();
    SetForegroundWindow(window_);
    const UINT selected = TrackPopupMenuEx(popup, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                           point.x, point.y, window_, nullptr);
    openMenu_ = false;
    DestroyMenu(popup);
    PostMessageW(window_, WM_NULL, 0, 0);
    if (selected >= PathChoice && selected - PathChoice < choices.size()) {
        group_.chooseEditor(choices[selected - PathChoice]);
        step();
    } else command(selected, tab);
}

void SidebarWindow::installTray() {
    tray_ = {};
    tray_.cbSize = sizeof(tray_);
    tray_.hWnd = window_;
    tray_.uID = 1;
    tray_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    tray_.uCallbackMessage = trayMessage;
    tray_.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(tray_.szTip, appName);
    trayFailed_ = !Shell_NotifyIconW(NIM_ADD, &tray_);
    if (!trayFailed_) {
        tray_.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &tray_);
    }
}

void SidebarWindow::present() {
    if (group_.exiting()) return;
    ShowWindow(window_, SW_SHOW);
    SetForegroundWindow(window_);
    group_.showOrRestore();
}

void SidebarWindow::command(UINT id, std::uint64_t tab) {
    if (group_.exiting()) return;
    switch (id) {
    case Maximize: group_.toggleMaximize(); break;
    case Minimize: group_.minimize(); break;
    case CloseTab: group_.close(tab ? tab : group_.active()); break;
    case DetachTab: group_.detach(tab); break;
    case Refresh: group_.scan(true); break;
    case ChooseEditor: pickEditor(); break;
    case Wider: group_.setWidth(group_.settings().width + 20); break;
    case Narrower: group_.setWidth(group_.settings().width - 20); break;
    case Pause: group_.togglePause(); break;
    case DetachAll: group_.detachAll(); break;
    case Present: present(); break;
    case Quit: observer_.stop(); group_.exit(); break;
    case Markdown: {
        const bool checked = Button_GetCheck(markdown_) == BST_CHECKED;
        log_.write(checked ? "markdown_enabled" : "markdown_disabled");
        if (checked && !preview_.create(window_, previewMessage)) {
            Button_SetCheck(markdown_, BST_UNCHECKED);
            group_.notice(L"无法创建 Markdown 预览窗口。");
            log_.write("markdown_view_failed");
            break;
        }
        if (!checked) preview_.hide();
        group_.setMarkdownPreview(checked);
        if (group_.active()) group_.activate(group_.active());
        break;
    }
    default: break;
    }
    step();
}

LRESULT SidebarWindow::message(UINT message, WPARAM w, LPARAM l) {
    if (message == taskbarCreated_ && taskbarCreated_) {
        installTray();
        return 0;
    }
    switch (message) {
    case WM_CREATE:
        createControls();
        taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
        PostMessageW(window_, setupMessage, 0, 0);
        return 0;
    case setupMessage:
        log_.write("started");
        installTray();
        hookFailed_ = !observer_.start(window_, eventsMessage);
        SetTimer(window_, scanTimer, 4000, nullptr);
        group_.scan();
        if (group_.hasForeground()) ShowWindow(window_, SW_SHOWNOACTIVATE);
        else if (!group_.hasAvailable()) ShowWindow(window_, SW_SHOW);
        step();
        return 0;
    case eventsMessage:
    case WM_ACTIVATE:
        wake();
        break;
    case previewMessage:
        step();
        preview_.refresh();
        return 0;
    case WM_TIMER:
        if (w == scanTimer) {
            group_.scan();
            group_.environmentChanged();
        }
        step();
        return 0;
    case WM_SIZE:
        placeControls();
        return 0;
    case WM_DPICHANGED:
        refreshFont();
        if (!group_.sidebarRect() && !dragging_) {
            const auto& rect = *reinterpret_cast<const RECT*>(l);
            SetWindowPos(window_, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        placeControls();
        PostMessageW(window_, displayMessage, 0, 0);
        return 0;
    case WM_DISPLAYCHANGE: case WM_SETTINGCHANGE: case displayMessage:
        group_.environmentChanged();
        wake();
        return 0;
    case WM_NCHITTEST: {
        POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(window_, &point);
        if (point.y >= 0 && point.y < pixels(28, GetDpiForWindow(window_))) return HTCAPTION;
        break;
    }
    case WM_ENTERSIZEMOVE:
        dragging_ = true;
        return 0;
    case WM_EXITSIZEMOVE: {
        dragging_ = false;
        RECT rect{};
        if (GetWindowRect(window_, &rect)) group_.sidebarMoved(fromWin(rect));
        step();
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(w) == Options) {
            RECT rect{};
            GetWindowRect(options_, &rect);
            menu({rect.left, rect.bottom}, false);
        } else command(LOWORD(w));
        return 0;
    case WM_NOTIFY: {
        const auto* note = reinterpret_cast<const NMHDR*>(l);
        if (note->hwndFrom != list_) break;
        if (note->code == NM_CLICK || note->code == NM_RETURN) {
            const int index = note->code == NM_CLICK ? reinterpret_cast<const NMITEMACTIVATE*>(l)->iItem
                                                    : ListView_GetNextItem(list_, -1, LVNI_SELECTED);
            if (const auto key = rowKey(index)) group_.activate(key);
            step();
        } else if (note->code == LVN_GETINFOTIPW) {
            auto* tip = reinterpret_cast<NMLVGETINFOTIPW*>(l);
            if (rowKey(tip->iItem)) wcsncpy_s(tip->pszText, static_cast<size_t>(tip->cchTextMax),
                                              rows_[tip->iItem].title.c_str(), _TRUNCATE);
        }
        return 0;
    }
    case WM_CONTEXTMENU: {
        POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (reinterpret_cast<HWND>(w) == list_) {
            if (point.x == -1 && point.y == -1) {
                const int row = ListView_GetNextItem(list_, -1, LVNI_SELECTED);
                RECT rect{};
                if (rowKey(row) && ListView_GetItemRect(list_, row, &rect, LVIR_LABEL)) {
                    point = {rect.left, rect.bottom};
                    ClientToScreen(list_, &point);
                    menu(point, true, rowKey(row));
                }
            } else {
                LVHITTESTINFO hit{};
                hit.pt = point;
                ScreenToClient(list_, &hit.pt);
                if (const auto key = rowKey(ListView_HitTest(list_, &hit))) menu(point, true, key);
            }
        } else if (point.x != -1) menu(point, false);
        return 0;
    }
    case trayMessage:
        if (LOWORD(l) == WM_CONTEXTMENU) menu({GET_X_LPARAM(w), GET_Y_LPARAM(w)}, false);
        else if (LOWORD(l) == NIN_SELECT || LOWORD(l) == NIN_KEYSELECT) command(Present);
        return 0;
    case presentMessage: command(Present); return 0;
    case WM_CLOSE: command(Quit); return 0;
    case WM_ENDSESSION:
        if (w && !group_.exiting()) {
            observer_.stop();
            group_.exit();
        }
        break;
    case WM_DESTROY:
        preview_.hide();
        observer_.stop();
        KillTimer(window_, tickTimer);
        KillTimer(window_, scanTimer);
        Shell_NotifyIconW(NIM_DELETE, &tray_);
        if (font_) DeleteObject(font_);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window_, message, w, l);
}

} // namespace
} // namespace sidebar

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    using namespace sidebar;
    const auto closeMutex = [](void* handle) { if (handle) CloseHandle(handle); };
    const std::unique_ptr<void, decltype(closeMutex)> mutex(CreateMutexW(nullptr, FALSE, instanceName), closeMutex);
    if (!mutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (const auto existing = FindWindowW(windowClass, nullptr)) PostMessageW(existing, presentMessage, 0, 0);
        return 0;
    }

    int argc{};
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;
    bool portable = false, diagnostics = false, invalid = false;
    std::wstring editor;
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view option(argv[i]);
        if (option == L"--portable") portable = true;
        else if (option == L"--diagnostics") diagnostics = true;
        else if (option == L"--editor" && i + 1 < argc) {
            editor = editorPath(argv[++i]);
            invalid = editor.empty();
        } else invalid = true;
    }
    LocalFree(argv);
    if (invalid) {
        MessageBoxW(nullptr, L"用法：Notepad4Sidebar.exe [--portable] [--diagnostics] [--editor 原版 Notepad4 路径]",
                    appName, MB_OK | MB_ICONINFORMATION);
        return 2;
    }

    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    if (!InitCommonControlsEx(&controls)) return 1;
    auto directory = configDirectory(portable);
    auto settings = loadSettings(directory);
    if (!editor.empty() && !samePath(editor, settings.editor)) {
        settings.editor = std::move(editor);
        settings.normal.reset();
        settings.monitor.clear();
        saveSettings(directory, settings);
    } else if (auto path = editorPath(settings.editor); !path.empty()) settings.editor = std::move(path);
    SidebarWindow app(std::move(directory), std::move(settings), diagnostics);
    const HWND window = app.create(instance);
    if (!window) return 1;
    MSG message{};
    BOOL result{};
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (GetActiveWindow() == window && IsDialogMessageW(window, &message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return result == -1 ? 1 : static_cast<int>(message.wParam);
}
