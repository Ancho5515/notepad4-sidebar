#pragma once

#include "group.h"

#include <condition_variable>
#include <mutex>
#include <thread>

namespace sidebar {

class PreviewWindow {
public:
    ~PreviewWindow();
    bool create(HWND recipient, UINT message);
    void show(const MarkdownPane& pane);
    void hide();
    void refresh();
    void stop();

private:
    struct Request {
        MarkdownSource source;
        int widthDip;
        bool operator==(const Request&) const = default;
    };
    struct Frame { TextStatus status; std::string rtf; };

    void run(std::stop_token stop);
    void request(std::optional<Request> next);
    void sizeControls();
    void replaceText(const Frame& frame);
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);

    HWND window_{}, label_{}, content_{}, recipient_{}, anchor_{};
    HMODULE richEdit_{};
    UINT message_{};
    Rect bounds_{};
    HFONT headerFont_{};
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
