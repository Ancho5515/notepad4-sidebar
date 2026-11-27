#pragma once

#include "group.h"
#include "markdown.h"

#include <condition_variable>
#include <mutex>
#include <thread>

namespace sidebar {

class PreviewWindow {
public:
    ~PreviewWindow();
    bool create(HWND recipient, UINT message, UINT linkErrorMessage);
    void setAppearance(Appearance appearance);
    void show(const MarkdownPane& pane);
    void hide();
    void refresh();
    void stop();

private:
    struct Request {
        MarkdownSource source;
        int widthDip;
        Appearance appearance;
        bool operator==(const Request&) const = default;
    };
    struct Frame { TextStatus status; RenderedMarkdown rendered; };

    void run(std::stop_token stop);
    void request(std::optional<Request> next);
    void sizeControls();
    void replaceText(Frame frame);
    void applyTextColors();
    bool currentDocument() const;
    void activateLink(LONG start, LONG end);
    LRESULT message(HWND window, UINT message, WPARAM w, LPARAM l);
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);

    HWND window_{}, label_{}, content_{}, recipient_{}, anchor_{};
    HMODULE richEdit_{};
    UINT message_{}, linkErrorMessage_{};
    Rect bounds_{};
    HFONT headerFont_{};
    Appearance appearance_ = Appearance::Light;
    std::vector<std::wstring> links_;
    std::optional<Request> visible_;
    std::mutex lock_;
    std::condition_variable_any changed_;
    std::optional<Request> request_;
    std::optional<Frame> ready_;
    std::stop_source currentRequest_;
    Win32Backend backend_;
    std::jthread worker_;
};

} // namespace sidebar
