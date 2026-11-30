#include "preview.h"
#include "link_target.h"

#include <cguid.h>
#include <ole2.h>
#include <richedit.h>
#include <richole.h>
#include <tom.h>
#include <windowsx.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>

struct __declspec(uuid("00020d03-0000-0000-c000-000000000046")) IRichEditOleCallback;

namespace sidebar {
namespace {
constexpr wchar_t previewClass[] = L"Notepad4Sidebar.MarkdownPreview";
constexpr wchar_t caption[] = L"Markdown 预览";

// Rich Edit needs in-memory OLE storage to display the generated EMF pictures.
class PictureStorage final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IRichEditOleCallback> {
    HRESULT STDMETHODCALLTYPE GetNewStorage(IStorage** storage) override {
        Microsoft::WRL::ComPtr<ILockBytes> bytes;
        const auto result = CreateILockBytesOnHGlobal(nullptr, TRUE, bytes.GetAddressOf());
        if (FAILED(result)) return result;
        return StgCreateDocfileOnILockBytes(bytes.Get(), STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, storage);
    }

    HRESULT STDMETHODCALLTYPE QueryInsertObject(LPCLSID type, IStorage*, LONG) override {
        return type && *type == CLSID_Picture_EnhMetafile ? S_OK : E_ACCESSDENIED;
    }

    HRESULT STDMETHODCALLTYPE GetInPlaceContext(LPOLEINPLACEFRAME*, LPOLEINPLACEUIWINDOW*, LPOLEINPLACEFRAMEINFO) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ShowContainerUI(BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DeleteObject(IOleObject*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE QueryAcceptData(IDataObject*, CLIPFORMAT*, DWORD, BOOL, HGLOBAL) override { return E_ACCESSDENIED; }
    HRESULT STDMETHODCALLTYPE ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetClipboardData(CHARRANGE*, DWORD, IDataObject**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDragDropEffect(BOOL, DWORD, LPDWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetContextMenu(WORD, IOleObject*, CHARRANGE*, HMENU*) override { return E_NOTIMPL; }
};

struct LinkLaunch {
    LinkTarget target;
    HWND recipient;
    UINT errorMessage;
};

void CALLBACK launchLink(PTP_CALLBACK_INSTANCE, void* context) {
    const std::unique_ptr<LinkLaunch> launch(static_cast<LinkLaunch*>(context));
    const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (!openLink(launch->target))
        PostMessageW(launch->recipient, launch->errorMessage, static_cast<WPARAM>(PreviewLinkError::OpenFailed), 0);
    if (SUCCEEDED(apartment)) CoUninitialize();
}

DWORD CALLBACK streamRtf(DWORD_PTR cookie, BYTE* bytes, LONG capacity, LONG* written) {
    auto& view = *reinterpret_cast<std::string_view*>(cookie);
    const auto count = std::min(view.size(), static_cast<std::size_t>(capacity));
    std::memcpy(bytes, view.data(), count);
    view.remove_prefix(count);
    *written = static_cast<LONG>(count);
    return 0;
}

bool scrollToHeading(ITextRange& range, std::optional<std::size_t> heading) {
    if (FAILED(range.SetRange(0, 0))) return false;
    if (!heading) return SUCCEEDED(range.ScrollIntoView(tomStart));
    LONG previous = -1, position{}, moved{};
    do {
        if (FAILED(range.GetStart(&position)) || position <= previous) break;
        Microsoft::WRL::ComPtr<ITextPara> paragraph;
        LONG style{};
        if (SUCCEEDED(range.GetPara(paragraph.GetAddressOf())) && paragraph && SUCCEEDED(paragraph->GetStyle(&style)) &&
            style >= tomParaStyleHeading6 && style <= tomParaStyleHeading1) {
            if (*heading == 0) return SUCCEEDED(range.ScrollIntoView(tomStart));
            --*heading;
        }
        previous = position;
    } while (SUCCEEDED(range.Move(tomParagraph, 1, &moved)) && moved);
    return false;
}
} // namespace

PreviewWindow::~PreviewWindow() { stop(); }

bool PreviewWindow::create(HWND recipient, UINT message, UINT linkErrorMessage) {
    if (window_) return true;
    richEdit_ = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!richEdit_) return false;
    const auto instance = GetModuleHandleW(nullptr);
    const WNDCLASSW cls{0, procedure, 0, 0, instance, nullptr, LoadCursorW(nullptr, IDC_ARROW),
                        nullptr, nullptr, previewClass};
    if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        stop();
        return false;
    }
    window_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, previewClass, caption, WS_POPUP | WS_CLIPCHILDREN,
                              0, 0, 1, 1, nullptr, nullptr, instance, this);
    if (!window_) {
        stop();
        return false;
    }
    label_ = CreateWindowExW(0, L"STATIC", caption, WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE | SS_NOPREFIX,
                             0, 0, 0, 0, window_, nullptr, instance, nullptr);
    content_ = CreateWindowExW(0, MSFTEDIT_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
                               0, 0, 0, 0, window_, nullptr, instance, nullptr);
    const Microsoft::WRL::ComPtr<IRichEditOleCallback> pictures = Microsoft::WRL::Make<PictureStorage>();
    if (!label_ || !content_ || !pictures ||
        !SendMessageW(content_, EM_SETOLECALLBACK, 0, reinterpret_cast<LPARAM>(pictures.Get()))) {
        stop();
        return false;
    }
    recipient_ = recipient;
    message_ = message;
    linkErrorMessage_ = linkErrorMessage;
    SendMessageW(content_, EM_SETUNDOLIMIT, 0, 0);
    SendMessageW(content_, EM_AUTOURLDETECT, FALSE, 0);
    const auto mask = SendMessageW(content_, EM_GETEVENTMASK, 0, 0);
    SendMessageW(content_, EM_SETEVENTMASK, 0, mask | ENM_LINK | ENM_MOUSEEVENTS);
    SendMessageW(content_, EM_SETEDITSTYLE, SES_NOFOCUSLINKNOTIFY, SES_NOFOCUSLINKNOTIFY);
    SendMessageW(content_, EM_EXLIMITTEXT, 0, markdownByteLimit + 6000);
    applyTextColors();
    return true;
}

void PreviewWindow::setAppearance(Appearance appearance) {
    if (appearance_ == appearance) return;
    appearance_ = appearance;
    if (!window_) return;
    InvalidateRect(window_, nullptr, TRUE);
    InvalidateRect(label_, nullptr, TRUE);
    if (!visible_) applyTextColors();
}

void PreviewWindow::show(const MarkdownPane& pane) {
    if (!window_) return;
    const HWND foreground = GetForegroundWindow();
    if (foreground != pane.source.window.hwnd && foreground != recipient_) return hide();
    Request next{pane.source, MulDiv(pane.bounds.width(), 96, static_cast<int>(pane.dpi)), appearance_};
    if (visible_ != next) {
        if (!visible_ || visible_->source != next.source) {
            links_.clear();
            headings_.clear();
            leftPress_.reset();
            SetWindowTextW(content_, L"正在更新预览…");
            applyTextColors();
        }
        visible_ = next;
        request(std::move(next));
        if (!worker_.joinable()) worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
    }
    if (!IsWindowVisible(window_) || pane.bounds != bounds_ || pane.source.window.hwnd != anchor_) {
        bounds_ = pane.bounds;
        anchor_ = pane.source.window.hwnd;
        if (SetWindowPos(window_, anchor_, bounds_.left, bounds_.top, bounds_.width(), bounds_.height(),
                         SWP_NOACTIVATE | SWP_SHOWWINDOW)) sizeControls();
    }
}

void PreviewWindow::hide() {
    if (!visible_) return;
    request(std::nullopt);
    visible_.reset();
    links_.clear();
    headings_.clear();
    leftPress_.reset();
    ShowWindow(window_, SW_HIDE);
    SetWindowTextW(content_, L"");
}

void PreviewWindow::stop() {
    hide();
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }
    if (window_) DestroyWindow(std::exchange(window_, nullptr));
    label_ = content_ = anchor_ = nullptr;
    if (headerFont_) DeleteObject(std::exchange(headerFont_, nullptr));
    if (richEdit_) FreeLibrary(std::exchange(richEdit_, nullptr));
}

void PreviewWindow::request(std::optional<Request> next) {
    {
        const std::lock_guard guard(lock_);
        currentRequest_.request_stop();
        currentRequest_ = std::stop_source{};
        request_ = std::move(next);
        ready_.reset();
    }
    changed_.notify_one();
}

void PreviewWindow::run(std::stop_token stop) {
    using namespace std::chrono_literals;
    std::unique_lock lock(lock_);
    while (changed_.wait(lock, stop, [&] { return request_.has_value(); }) && !stop.stop_requested()) {
        const auto current = *request_;
        const auto canceled = currentRequest_.get_token();
        TextStatus previousStatus = TextStatus::Skipped;
        std::wstring previousText;
        do {
            lock.unlock();
            LASTINPUTINFO lastInput{sizeof(lastInput), 0};
            GetLastInputInfo(&lastInput);
            const auto started = GetTickCount64();
            auto snapshot = backend_.markdownText(current.source, canceled);
            std::optional<Frame> frame;
            if (!canceled.stop_requested() && snapshot.status != TextStatus::Skipped &&
                (snapshot.status != previousStatus || snapshot.text != previousText)) {
                previousStatus = snapshot.status;
                previousText = std::move(snapshot.text);
                frame = Frame{previousStatus, previousStatus == TextStatus::Ready ?
                    renderMarkdown(previousText, current.widthDip, current.appearance) : RenderedMarkdown{}};
            }
            lock.lock();
            if (canceled.stop_requested() || stop.stop_requested()) break;
            if (frame) {
                const bool notify = !ready_;
                ready_ = std::move(frame);
                if (notify && !PostMessageW(recipient_, message_, 0, 0)) ready_.reset();
            }
            const auto interval = previousStatus == TextStatus::Unavailable ? 800ms :
                                  previousText.size() > 65536 ? 320ms : 200ms;
            while (!stop.stop_requested() && !changed_.wait_for(lock, stop, interval, [&] { return canceled.stop_requested(); })) {
                LASTINPUTINFO now{sizeof(now), 0};
                GetLastInputInfo(&now);
                if (now.dwTime != lastInput.dwTime || GetTickCount64() - started >= 950) break;
            }
        } while (!canceled.stop_requested() && !stop.stop_requested());
    }
}

void PreviewWindow::refresh() {
    std::optional<Frame> next;
    {
        const std::lock_guard guard(lock_);
        next = std::exchange(ready_, std::nullopt);
    }
    if (next && currentDocument()) replaceText(std::move(*next));
}

bool PreviewWindow::currentDocument() const {
    if (!visible_ || !IsWindowVisible(window_)) return false;
    const HWND foreground = GetForegroundWindow();
    if (foreground != visible_->source.window.hwnd && foreground != recipient_) return false;
    const auto editorCaption = backend_.title(visible_->source.window);
    return markdownDocument(editorCaption) == visible_->source.document;
}

void PreviewWindow::replaceText(Frame frame) {
    POINT scroll{};
    SendMessageW(content_, EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
    SendMessageW(content_, WM_SETREDRAW, FALSE, 0);
    links_.clear();
    headings_.clear();
    leftPress_.reset();
    applyTextColors();
    const wchar_t* status = nullptr;
    if (frame.status == TextStatus::TooLarge) status = L"文档超过 256 KiB，已暂停预览。";
    else if (frame.status == TextStatus::Unavailable) status = L"无法读取当前编辑窗口，稍后重试。";
    else if (frame.rendered.rtf.empty()) status = L"文档排版超出预览上限。";
    else {
        std::string_view input(frame.rendered.rtf);
        EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&input), 0, streamRtf};
        SendMessageW(content_, EM_STREAMIN, SF_RTF, reinterpret_cast<LPARAM>(&stream));
        if (stream.dwError) status = L"无法显示 Markdown 预览。";
        else {
            links_ = std::move(frame.rendered.links);
            headings_ = std::move(frame.rendered.headings);
            SendMessageW(content_, EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
        }
    }
    if (status) {
        SetWindowTextW(content_, L"");
        applyTextColors();
        SetWindowTextW(content_, status);
    }
    SendMessageW(content_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(content_, nullptr, TRUE);
}

void PreviewWindow::applyTextColors() {
    if (!content_) return;
    const auto colors = palette(appearance_);
    SendMessageW(content_, EM_SETBKGNDCOLOR, FALSE, colors.canvas.value());
    CHARFORMAT2W format{};
    format.cbSize = sizeof(format);
    format.dwMask = CFM_COLOR;
    format.crTextColor = colors.text.value();
    SendMessageW(content_, EM_SETCHARFORMAT, SCF_DEFAULT, reinterpret_cast<LPARAM>(&format));
}

bool PreviewWindow::activateLink(LONG start, LONG end, bool shellGesture) {
    using Microsoft::WRL::ComPtr;
    if (links_.empty() || !currentDocument()) return false;
    ComPtr<IRichEditOle> richOle;
    ComPtr<ITextDocument> document;
    ComPtr<ITextRange> range;
    ComPtr<ITextRange2> link;
    if (!SendMessageW(content_, EM_GETOLEINTERFACE, 0, reinterpret_cast<LPARAM>(richOle.GetAddressOf())) ||
        FAILED(richOle.As(&document)) || FAILED(document->Range(start, end, range.GetAddressOf())) ||
        FAILED(range.As(&link))) return false;
    BSTR url{};
    if (FAILED(link->GetURL(&url)) || !url) return false;
    std::wstring_view id(url, SysStringLen(url));
    if (id.size() >= 2 && id.front() == L'"' && id.back() == L'"') {
        id.remove_prefix(1);
        id.remove_suffix(1);
    }
    std::wstring_view href;
    if (id.starts_with(markdownLinkPrefix)) {
        id.remove_prefix(markdownLinkPrefix.size());
        std::size_t index = 0;
        for (const auto c : id) {
            if (c < L'0' || c > L'9' || index >= links_.size()) { index = links_.size(); break; }
            index = index * 10 + static_cast<std::size_t>(c - L'0');
        }
        if (!id.empty() && index < links_.size()) href = links_[index];
    }
    SysFreeString(url);
    if (href.starts_with(L'#')) {
        const auto fragment = linkFragment(href);
        if (fragment) {
            if (fragment->empty() && scrollToHeading(*range.Get(), std::nullopt)) return true;
            const auto heading = std::ranges::find(headings_, *fragment);
            if (!fragment->empty() && heading != headings_.end() &&
                scrollToHeading(*range.Get(), static_cast<std::size_t>(heading - headings_.begin()))) return true;
        }
        PostMessageW(recipient_, linkErrorMessage_, static_cast<WPARAM>(PreviewLinkError::MissingHeading), 0);
        return true;
    }
    if (!shellGesture) return false;
    auto target = resolveLink(href, visible_->source.document);
    if (target) {
        auto launch = std::make_unique<LinkLaunch>(LinkLaunch{std::move(*target), recipient_, linkErrorMessage_});
        if (TrySubmitThreadpoolCallback(launchLink, launch.get(), nullptr)) {
            launch.release();
            return true;
        }
    }
    PostMessageW(recipient_, linkErrorMessage_, static_cast<WPARAM>(PreviewLinkError::OpenFailed), 0);
    return true;
}

bool PreviewWindow::clickAnchor(UINT mouseMessage, WPARAM keys, LPARAM location) {
    // An unfocused Rich Edit does not consistently send EN_LINK for plain left clicks.
    if (mouseMessage != WM_LBUTTONDOWN && mouseMessage != WM_LBUTTONUP) return false;
    POINTL point{GET_X_LPARAM(location), GET_Y_LPARAM(location)};
    const bool plain = !(keys & (MK_CONTROL | MK_SHIFT));
    if (mouseMessage == WM_LBUTTONDOWN) {
        leftPress_ = plain ? std::optional{point} : std::nullopt;
        return false;
    }
    const auto press = std::exchange(leftPress_, std::nullopt);
    if (!plain || !press || links_.empty()) return false;
    const auto dpi = GetDpiForWindow(content_);
    if (std::abs(point.x - press->x) >= GetSystemMetricsForDpi(SM_CXDRAG, dpi) ||
        std::abs(point.y - press->y) >= GetSystemMetricsForDpi(SM_CYDRAG, dpi)) return false;
    const auto position = static_cast<LONG>(SendMessageW(content_, EM_CHARFROMPOS, 0, reinterpret_cast<LPARAM>(&point)));
    return position >= 0 && activateLink(position, position + 1, false);
}

void PreviewWindow::sizeControls() {
    if (!content_) return;
    RECT bounds{};
    GetClientRect(window_, &bounds);
    const UINT dpi = GetDpiForWindow(window_);
    const int padding = pixels(12, dpi), bar = pixels(28, dpi);
    MoveWindow(label_, padding, 0, std::max(0, static_cast<int>(bounds.right) - padding), bar, TRUE);
    MoveWindow(content_, 0, bar, bounds.right, std::max(0, static_cast<int>(bounds.bottom) - bar), TRUE);
    SendMessageW(content_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(padding, padding));
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi)) {
        const auto font = CreateFontIndirectW(&metrics.lfMessageFont);
        if (font) {
            SendMessageW(label_, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            if (headerFont_) DeleteObject(headerFont_);
            headerFont_ = font;
        }
    }
}

LRESULT CALLBACK PreviewWindow::procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(l);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    const auto self = reinterpret_cast<PreviewWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->message(window, message, w, l) : DefWindowProcW(window, message, w, l);
}

LRESULT PreviewWindow::message(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (message == WM_CLOSE) return 0;
    if (message == WM_ERASEBKGND || (message == WM_CTLCOLORSTATIC && reinterpret_cast<HWND>(l) == label_)) {
        const auto dc = reinterpret_cast<HDC>(w);
        const auto colors = palette(appearance_);
        const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, colors.surface.value());
        if (message == WM_CTLCOLORSTATIC) {
            SetTextColor(dc, colors.text.value());
            SetBkColor(dc, colors.surface.value());
            return reinterpret_cast<LRESULT>(brush);
        }
        RECT bounds{};
        GetClientRect(window, &bounds);
        FillRect(dc, &bounds, brush);
        return 1;
    }
    if (message == WM_NOTIFY) {
        const auto* note = reinterpret_cast<const NMHDR*>(l);
        if (note->hwndFrom == content_ && note->code == EN_MSGFILTER) {
            const auto& input = *reinterpret_cast<const MSGFILTER*>(l);
            if (clickAnchor(input.msg, input.wParam, input.lParam)) return 1;
        }
        if (note->hwndFrom == content_ && note->code == EN_LINK) {
            const auto& link = *reinterpret_cast<const ENLINK*>(l);
            const bool shellGesture = link.msg == WM_RBUTTONUP && (link.wParam & MK_CONTROL);
            if (shellGesture && activateLink(link.chrg.cpMin, link.chrg.cpMax, true)) return 1;
        }
    }
    return DefWindowProcW(window, message, w, l);
}

} // namespace sidebar
