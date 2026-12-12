// ==WindhawkMod==
// @id              explorer-multipane
// @name            资源管理器多窗格
// @description     在 Windows 11 资源管理器的文件列表区域内嵌独立 Shell 文件视图
// @version         0.1.1
// @author          Ancho
// @github          https://github.com/Ancho5515/sidebar
// @include         explorer.exe
// @architecture    amd64
// @compilerOptions -lcomctl32 -lole32 -loleaut32 -lshell32 -luuid
// ==/WindhawkMod==

// ==WindhawkModSettings==
// - startSplit: false
//   $name: 打开资源管理器时使用左右双窗格
// ==/WindhawkModSettings==

// SPDX-License-Identifier: MIT

#include <windows.h>
#include <winternl.h>
#include <commctrl.h>
#include <exdisp.h>
#include <shlguid.h>
#include <shlobj.h>
#include <wrl/client.h>

#include <atomic>
#include <cwchar>
#include <memory>

namespace {

using Microsoft::WRL::ComPtr;
constexpr UINT_PTR kSubclassId = 1;
constexpr UINT kSingleCommand = 0xA5D0;
constexpr UINT kSplitCommand = 0xA5E0;
constexpr wchar_t kTabClass[] = L"ShellTabWindowClass";
constexpr wchar_t kViewClass[] = L"SHELLDLL_DefView";
constexpr wchar_t kPaneName[] = L"附加文件窗格";

std::atomic<bool> g_running{false};
bool g_startSplit;
UINT g_attachMessage;
UINT g_detachMessage;
UINT g_startMessage;
decltype(&CreateWindowExW) g_createWindowExW;

bool HasClass(HWND window, PCWSTR expected) {
    wchar_t name[80];
    return GetClassNameW(window, name, ARRAYSIZE(name)) && wcscmp(name, expected) == 0;
}

bool IsExplorerFrame(HWND window) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    return process == GetCurrentProcessId() && GetAncestor(window, GA_ROOT) == window &&
           HasClass(window, L"CabinetWClass");
}

HWND VisibleTab(HWND frame) {
    HWND active = nullptr;
    for (HWND tab = nullptr; (tab = FindWindowExW(frame, tab, kTabClass, nullptr));) {
        if (GetWindowLongPtrW(tab, GWL_STYLE) & WS_VISIBLE) {
            if (active) return nullptr;
            active = tab;
        }
    }
    return active;
}

struct Slot {
    HWND parent = nullptr;
    HWND view = nullptr;
};

Slot FindSlot(HWND tab) {
    HWND duiView = FindWindowExW(tab, nullptr, L"DUIViewWndClassName", nullptr);
    if (!duiView) return {};
    HWND directUI = FindWindowExW(duiView, nullptr, L"DirectUIHWND", nullptr);
    if (!directUI) return {};
    Slot slot;
    for (HWND sink = nullptr; (sink = FindWindowExW(directUI, sink, L"CtrlNotifySink", nullptr));) {
        HWND view = FindWindowExW(sink, nullptr, kViewClass, nullptr);
        if (!view || !(GetWindowLongPtrW(view, GWL_STYLE) & WS_VISIBLE)) continue;
        RECT bounds{}, client{};
        GetWindowRect(view, &bounds);
        MapWindowPoints(HWND_DESKTOP, sink, reinterpret_cast<POINT*>(&bounds), 2);
        GetClientRect(sink, &client);
        if (slot.view || IsRectEmpty(&client) || !EqualRect(&bounds, &client) ||
            GetWindowThreadProcessId(view, nullptr) != GetCurrentThreadId() ||
            GetWindowThreadProcessId(sink, nullptr) != GetCurrentThreadId()) return {};
        slot = {sink, view};
    }
    return slot;
}

using Pidl = std::unique_ptr<ITEMIDLIST, decltype(&CoTaskMemFree)>;

Pidl PrimaryFolder(HWND frame, HWND tab, HWND viewWindow) {
    Pidl folder(nullptr, CoTaskMemFree);
    ComPtr<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER,
                                IID_PPV_ARGS(windows.GetAddressOf())))) return folder;
    long count = 0;
    if (FAILED(windows->get_Count(&count))) return folder;
    for (long i = 0; i < count; ++i) {
        VARIANT index{};
        index.vt = VT_I4;
        index.lVal = i;
        ComPtr<IDispatch> item;
        ComPtr<IWebBrowser2> web;
        SHANDLE_PTR frameId = 0;
        if (FAILED(windows->Item(index, item.GetAddressOf())) || !item ||
            FAILED(item.As(&web)) || FAILED(web->get_HWND(&frameId)) ||
            reinterpret_cast<HWND>(frameId) != frame) continue;
        ComPtr<IServiceProvider> services;
        ComPtr<IShellBrowser> browser;
        HWND tabWindow = nullptr;
        if (FAILED(item.As(&services)) ||
            FAILED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(browser.GetAddressOf()))) ||
            FAILED(browser->GetWindow(&tabWindow)) || tabWindow != tab) continue;
        ComPtr<IShellView> view;
        ComPtr<IFolderView> folderView;
        HWND actualView = nullptr;
        ComPtr<IPersistFolder2> persist;
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (SUCCEEDED(browser->QueryActiveShellView(view.GetAddressOf())) && view &&
            SUCCEEDED(view->GetWindow(&actualView)) && actualView == viewWindow &&
            SUCCEEDED(view.As(&folderView)) &&
            SUCCEEDED(folderView->GetFolder(IID_PPV_ARGS(persist.GetAddressOf()))) &&
            SUCCEEDED(persist->GetCurFolder(&pidl))) folder.reset(pidl);
        break;
    }
    return folder;
}

class Split : public std::enable_shared_from_this<Split> {
public:
    Split(HWND tab, Slot slot) : tab_(tab), parent_(slot.parent), view_(slot.view) {}

    bool Start(HWND frame) {
        initializing_ = true;
        const bool started = CreateView(frame);
        initializing_ = false;
        if (!started || stopping_) {
            Stop(false);
            return false;
        }
        Arrange();
        return !stopping_;
    }

    bool Stop(bool restore) {
        stopping_ = true;
        RemoveWindowSubclass(tab_, TabProc, kSubclassId);
        RemoveWindowSubclass(parent_, ParentProc, kSubclassId);
        RemoveWindowSubclass(view_, ViewProc, kSubclassId);
        if (restore && GetParent(view_) == parent_) {
            RECT area{};
            GetClientRect(parent_, &area);
            Position(view_, area);
        }
        if (initializing_) return false;
        if (initialized_) {
            initialized_ = false;
            browser_->Destroy();
        }
        browser_.Reset();
        if (pane_) DestroyWindow(pane_);
        pane_ = nullptr;
        if (ole_) OleUninitialize();
        ole_ = false;
        owner_.reset();
        return true;
    }

    static std::shared_ptr<Split> Get(HWND tab) {
        DWORD_PTR data = 0;
        if (!GetWindowSubclass(tab, TabProc, kSubclassId, &data)) return {};
        return reinterpret_cast<Split*>(data)->shared_from_this();
    }

private:
    bool CreateView(HWND frame) {
        owner_ = shared_from_this();
        const auto data = reinterpret_cast<DWORD_PTR>(this);
        if (!SetWindowSubclass(tab_, TabProc, kSubclassId, data) ||
            !SetWindowSubclass(parent_, ParentProc, kSubclassId, data) ||
            !SetWindowSubclass(view_, ViewProc, kSubclassId, data)) return false;
        if (FAILED(OleInitialize(nullptr))) return false;
        ole_ = true;
        auto folder = PrimaryFolder(frame, tab_, view_);
        if (stopping_ || !g_running) return false;
        if (!folder) {
            PIDLIST_ABSOLUTE fallback = nullptr;
            if (FAILED(SHGetKnownFolderIDList(FOLDERID_Profile, 0, nullptr, &fallback))) return false;
            folder.reset(fallback);
        }
        if (stopping_) return false;
        pane_ = CreateWindowExW(0, WC_STATICW, kPaneName, WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                0, 0, 0, 0, parent_, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!pane_) return false;
        HRESULT hr = CoCreateInstance(CLSID_ExplorerBrowser, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(browser_.GetAddressOf()));
        if (SUCCEEDED(hr) && !stopping_) {
            const FOLDERSETTINGS settings{FVM_DETAILS, 0};
            const RECT initial{0, 0, 1, 1};
            hr = browser_->Initialize(pane_, &initial, &settings);
            initialized_ = SUCCEEDED(hr);
        }
        if (SUCCEEDED(hr) && !stopping_) hr = browser_->SetOptions(EBO_NOBORDER);
        if (SUCCEEDED(hr) && !stopping_) hr = browser_->BrowseToIDList(folder.get(), SBSP_ABSOLUTE);
        Wh_Log(L"附加 Shell 视图初始化：0x%08X", static_cast<unsigned>(hr));
        return SUCCEEDED(hr) && !stopping_;
    }

    static void Position(HWND window, const RECT& area) {
        SetWindowPos(window, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }

    void Arrange() {
        if (stopping_ || initializing_ || !browser_ || !pane_) return;
        RECT full{};
        GetClientRect(parent_, &full);
        const int minimum = MulDiv(180, GetDpiForWindow(parent_), 96);
        const int gap = MulDiv(6, GetDpiForWindow(parent_), 96);
        native_ = full;
        if (full.right < 2 * minimum + gap || full.bottom < minimum) {
            ShowWindow(pane_, SW_HIDE);
            Position(view_, native_);
            return;
        }
        native_.right = (full.right - gap) / 2;
        const RECT extra{native_.right + gap, 0, full.right, full.bottom};
        Position(view_, native_);
        Position(pane_, extra);
        const RECT browserRect{0, 0, extra.right - extra.left, extra.bottom};
        auto browser = browser_;
        browser->SetRect(nullptr, browserRect);
        if (pane_) ShowWindow(pane_, SW_SHOWNOACTIVATE);
    }

    static LRESULT CALLBACK TabProc(HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
        auto self = reinterpret_cast<Split*>(data)->shared_from_this();
        if (msg == WM_DESTROY) self->Stop(false);
        return DefSubclassProc(window, msg, wp, lp);
    }

    static LRESULT CALLBACK ParentProc(HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
        auto self = reinterpret_cast<Split*>(data)->shared_from_this();
        if (msg == WM_DESTROY) self->Stop(false);
        LRESULT result = DefSubclassProc(window, msg, wp, lp);
        if (msg == WM_SIZE || msg == WM_DPICHANGED_AFTERPARENT) self->Arrange();
        return result;
    }

    static LRESULT CALLBACK ViewProc(HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
        auto self = reinterpret_cast<Split*>(data)->shared_from_this();
        if (msg == WM_DESTROY) self->Stop(false);
        auto result = DefSubclassProc(window, msg, wp, lp);
        if (msg == WM_WINDOWPOSCHANGING && !self->initializing_ && !self->stopping_ &&
            !IsRectEmpty(&self->native_)) {
            auto& pos = *reinterpret_cast<WINDOWPOS*>(lp);
            if ((pos.flags & (SWP_NOMOVE | SWP_NOSIZE)) != (SWP_NOMOVE | SWP_NOSIZE)) {
                const RECT& rect = self->native_;
                pos.flags &= ~(SWP_NOMOVE | SWP_NOSIZE);
                pos.x = rect.left;
                pos.y = rect.top;
                pos.cx = rect.right - rect.left;
                pos.cy = rect.bottom - rect.top;
            }
        }
        return result;
    }

    const HWND tab_, parent_, view_;
    HWND pane_ = nullptr;
    RECT native_{};
    ComPtr<IExplorerBrowser> browser_;
    std::shared_ptr<Split> owner_;
    bool ole_ = false;
    bool initialized_ = false;
    bool initializing_ = false;
    bool stopping_ = false;
};

// A stalled apartment must keep its callback code mapped until Explorer exits.
void KeepModuleMapped() {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<PCWSTR>(&KeepModuleMapped), &module);
}

LRESULT CALLBACK FrameProc(HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_NCDESTROY || msg == g_detachMessage || !g_running) {
        bool clean = true;
        for (HWND tab = nullptr; (tab = FindWindowExW(window, tab, kTabClass, nullptr));) {
            if (auto split = Split::Get(tab)) clean = split->Stop(msg != WM_NCDESTROY) && clean;
        }
        if (!clean) KeepModuleMapped();
        if (msg != WM_NCDESTROY) {
            if (HMENU menu = GetSystemMenu(window, FALSE)) {
                DeleteMenu(menu, kSingleCommand, MF_BYCOMMAND);
                DeleteMenu(menu, kSplitCommand, MF_BYCOMMAND);
            }
        }
        RemoveWindowSubclass(window, FrameProc, kSubclassId);
        if (msg == g_detachMessage) return 1;
    } else if (msg == g_startMessage || (msg == WM_SYSCOMMAND && (wp == kSplitCommand || wp == kSingleCommand))) {
        if (HWND tab = VisibleTab(window)) {
            if (auto existing = Split::Get(tab)) {
                if (wp == kSingleCommand) existing->Stop(true);
            } else if (wp == kSplitCommand || msg == g_startMessage) {
                if (auto slot = FindSlot(tab); slot.view) std::make_shared<Split>(tab, slot)->Start(window);
            }
        }
        return 0;
    }
    return DefSubclassProc(window, msg, wp, lp);
}

void AttachFrame(HWND window) {
    if (!g_running || !IsExplorerFrame(window) || GetWindowSubclass(window, FrameProc, kSubclassId, nullptr)) return;
    HMENU menu = GetSystemMenu(window, FALSE);
    if (!menu || GetMenuState(menu, kSingleCommand, MF_BYCOMMAND) != static_cast<UINT>(-1) ||
        GetMenuState(menu, kSplitCommand, MF_BYCOMMAND) != static_cast<UINT>(-1) ||
        !SetWindowSubclass(window, FrameProc, kSubclassId, 0)) return;
    if (!AppendMenuW(menu, MF_STRING, kSplitCommand, L"多窗格：左右双窗格") ||
        !AppendMenuW(menu, MF_STRING, kSingleCommand, L"多窗格：恢复原生单窗格")) {
        DeleteMenu(menu, kSingleCommand, MF_BYCOMMAND);
        DeleteMenu(menu, kSplitCommand, MF_BYCOMMAND);
        RemoveWindowSubclass(window, FrameProc, kSubclassId);
        return;
    }
    if (g_startSplit && !IsIconic(window)) PostMessageW(window, g_startMessage, 0, 0);
}

LRESULT CALLBACK AttachHook(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        const auto& message = *reinterpret_cast<const CWPSTRUCT*>(lp);
        if (message.message == g_attachMessage) AttachFrame(message.hwnd);
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

BOOL CALLBACK AttachExisting(HWND window, LPARAM) {
    if (!IsExplorerFrame(window)) return TRUE;
    const DWORD thread = GetWindowThreadProcessId(window, nullptr);
    if (thread == GetCurrentThreadId()) {
        AttachFrame(window);
    } else if (HHOOK hook = SetWindowsHookExW(WH_CALLWNDPROC, AttachHook, nullptr, thread)) {
        SendMessageTimeoutW(window, g_attachMessage, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 1500, nullptr);
        UnhookWindowsHookEx(hook);
    }
    return TRUE;
}

BOOL CALLBACK DetachExisting(HWND window, LPARAM) {
    if (IsExplorerFrame(window) &&
        !SendMessageTimeoutW(window, g_detachMessage, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 1500, nullptr) &&
        IsWindow(window)) {
        KeepModuleMapped();
        PostMessageW(window, g_detachMessage, 0, 0);
        Wh_Log(L"Explorer UI 线程暂未响应。回调保留至清理完成或 Explorer 退出。");
    }
    return TRUE;
}

HWND WINAPI CreateWindowHook(DWORD exStyle, LPCWSTR className, LPCWSTR title, DWORD style, int x, int y,
                             int width, int height, HWND parent, HMENU menu, HINSTANCE instance, LPVOID param) {
    HWND window = g_createWindowExW(exStyle, className, title, style, x, y, width, height, parent, menu, instance, param);
    if (window && g_running && !(style & WS_CHILD) && IS_INTRESOURCE(className) == FALSE &&
        className && wcscmp(className, L"CabinetWClass") == 0) AttachFrame(window);
    if (window && g_running && g_startSplit && !IS_INTRESOURCE(className) && className &&
        wcscmp(className, kViewClass) == 0 && HasClass(parent, L"CtrlNotifySink")) {
        HWND frame = GetAncestor(parent, GA_ROOT);
        if (IsExplorerFrame(frame) && !IsIconic(frame)) PostMessageW(frame, g_startMessage, 0, 0);
    }
    return window;
}

bool SupportedWindows() {
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    auto versionFunction = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),
                                                                           "RtlGetVersion"));
    RTL_OSVERSIONINFOEXW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    return versionFunction && versionFunction(reinterpret_cast<PRTL_OSVERSIONINFOW>(&version)) == 0 &&
           version.dwMajorVersion == 10 && version.dwBuildNumber >= 22621 && version.wProductType == VER_NT_WORKSTATION;
}

}  // namespace

BOOL Wh_ModInit() {
    if (!SupportedWindows()) return FALSE;
    g_attachMessage = RegisterWindowMessageW(L"Ancho.ExplorerMultiPane.Attach.1");
    g_detachMessage = RegisterWindowMessageW(L"Ancho.ExplorerMultiPane.Detach.1");
    g_startMessage = RegisterWindowMessageW(L"Ancho.ExplorerMultiPane.Start.1");
    g_startSplit = Wh_GetIntSetting(L"startSplit") != 0;
    if (!g_attachMessage || !g_detachMessage || !g_startMessage ||
        !Wh_SetFunctionHook(reinterpret_cast<void*>(CreateWindowExW), reinterpret_cast<void*>(CreateWindowHook),
                            reinterpret_cast<void**>(&g_createWindowExW))) return FALSE;
    g_running = true;
    return TRUE;
}

void Wh_ModAfterInit() {
    EnumWindows(AttachExisting, 0);
}

void Wh_ModBeforeUninit() {
    g_running = false;
    EnumWindows(DetachExisting, 0);
}

BOOL Wh_ModSettingsChanged(BOOL* reload) {
    *reload = TRUE;
    return TRUE;
}
