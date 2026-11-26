#include "preview.h"
#include "markdown.h"

#include <richedit.h>

#include <chrono>
#include <cstring>

namespace sidebar {
namespace {
constexpr wchar_t previewClass[] = L"Notepad4Sidebar.MarkdownPreview";
constexpr wchar_t caption[] = L"Markdown 预览";

DWORD CALLBACK streamRtf(DWORD_PTR cookie, BYTE* bytes, LONG capacity, LONG* written) {
    auto& view = *reinterpret_cast<std::string_view*>(cookie);
    const auto count = std::min(view.size(), static_cast<std::size_t>(capacity));
    std::memcpy(bytes, view.data(), count);
    view.remove_prefix(count);
    *written = static_cast<LONG>(count);
    return 0;
}
} // namespace

PreviewWindow::~PreviewWindow() { stop(); }

bool PreviewWindow::create(HWND recipient, UINT message) {
    if (window_) return true;
    richEdit_ = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!richEdit_) return false;
    const auto instance = GetModuleHandleW(nullptr);
    const WNDCLASSW cls{0, procedure, 0, 0, instance, nullptr, LoadCursorW(nullptr, IDC_ARROW),
                        GetSysColorBrush(COLOR_BTNFACE), nullptr, previewClass};
    if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        stop();
        return false;
    }
    window_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, previewClass, caption, WS_POPUP | WS_CLIPCHILDREN,
                              0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
    if (!window_) {
        stop();
        return false;
    }
    label_ = CreateWindowExW(0, L"STATIC", caption, WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE | SS_NOPREFIX,
                             0, 0, 0, 0, window_, nullptr, instance, nullptr);
    content_ = CreateWindowExW(0, MSFTEDIT_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
                               0, 0, 0, 0, window_, nullptr, instance, nullptr);
    if (!label_ || !content_) {
        stop();
        return false;
    }
    recipient_ = recipient;
    message_ = message;
    SendMessageW(content_, EM_SETUNDOLIMIT, 0, 0);
    SendMessageW(content_, EM_AUTOURLDETECT, FALSE, 0);
    SendMessageW(content_, EM_EXLIMITTEXT, 0, markdownByteLimit + 6000);
    return true;
}

void PreviewWindow::show(const MarkdownPane& pane) {
    if (!window_) return;
    const HWND foreground = GetForegroundWindow();
    if (foreground != pane.source.window.hwnd && foreground != recipient_) return hide();
    Request next{pane.source, MulDiv(pane.bounds.width(), 96, static_cast<int>(pane.dpi))};
    if (visible_ != next) {
        if (!visible_ || visible_->source != next.source) SetWindowTextW(content_, L"正在更新预览…");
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
                frame = Frame{previousStatus, previousStatus == TextStatus::Ready ? renderMarkdown(previousText, current.widthDip) : std::string{}};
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
    if (!next || !visible_ || !IsWindowVisible(window_)) return;
    const HWND foreground = GetForegroundWindow();
    if (foreground != visible_->source.window.hwnd && foreground != recipient_) return;
    const auto editorCaption = backend_.title(visible_->source.window);
    if (markdownDocument(editorCaption) != visible_->source.document) return;
    replaceText(*next);
}

void PreviewWindow::replaceText(const Frame& frame) {
    if (frame.status == TextStatus::TooLarge) {
        SetWindowTextW(content_, L"文档超过 256 KiB，已暂停预览。");
        return;
    }
    if (frame.status == TextStatus::Unavailable) {
        SetWindowTextW(content_, L"无法读取当前编辑窗口，稍后重试。");
        return;
    }
    if (frame.rtf.empty()) {
        SetWindowTextW(content_, L"文档排版超出预览上限。");
        return;
    }

    POINT scroll{};
    SendMessageW(content_, EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
    SendMessageW(content_, WM_SETREDRAW, FALSE, 0);
    std::string_view input(frame.rtf);
    EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&input), 0, streamRtf};
    SendMessageW(content_, EM_STREAMIN, SF_RTF, reinterpret_cast<LPARAM>(&stream));
    if (stream.dwError) SetWindowTextW(content_, L"无法显示 Markdown 预览。");
    else SendMessageW(content_, EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
    SendMessageW(content_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(content_, nullptr, TRUE);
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
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (message == WM_CLOSE) return 0;
    return DefWindowProcW(window, message, w, l);
}

} // namespace sidebar
