#pragma once

#include "model.h"

#include <windows.h>

#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace sidebar {

Rect fromWin(RECT rect);
RECT toWin(Rect rect);
bool samePath(std::wstring_view a, std::wstring_view b);

struct Monitor {
    HMONITOR handle{};
    Rect screen, work;
    unsigned dpi = 96;
    std::wstring name;
};
Monitor monitorAt(Rect screenRect);
Monitor monitorOf(HWND hwnd);

struct WindowId {
    HWND hwnd{};
    DWORD pid{}, thread{};
    std::uint64_t started{};
    bool operator==(const WindowId&) const = default;
};

struct MarkdownSource {
    WindowId window;
    std::uint64_t member;
    std::wstring document;
    bool operator==(const MarkdownSource&) const = default;
};

enum class TextStatus { Ready, Skipped, Unavailable, TooLarge };
struct MarkdownText {
    TextStatus status;
    std::wstring text;
};

struct Observation {
    Rect outer, visible;
    bool iconic{}, zoomed{}, blocked{}, hung{}, canLayout{};
};

struct Snapshot {
    WindowId id;
    std::wstring image;
    WINDOWPLACEMENT placement{};
    Observation state;
};

struct Discovery {
    std::vector<Snapshot> windows;
    bool inaccessible = false;
};

class Win32Backend {
public:
    explicit Win32Backend(std::wstring windowClass = L"Notepad4");
    Discovery discover(std::wstring_view path) const;
    bool candidateClass(HWND window) const;
    bool matches(const WindowId& id) const;
    std::optional<Observation> observe(const WindowId& id) const;
    std::wstring title(const WindowId& id) const;
    bool queryEditorBackground(const WindowId& id, SENDASYNCPROC reply, ULONG_PTR token) const;
    MarkdownText markdownText(const MarkdownSource& source, std::stop_token canceled) const;
    HWND rootOwner(HWND window) const;
    HWND popup(const WindowId& id) const;
    bool menuOpen(HWND foreground) const;

    bool move(const WindowId& id, Rect visible) const;
    bool normalize(const WindowId& id) const;
    bool minimize(const WindowId& id) const;
    bool activate(const WindowId& id) const;
    void flash(const WindowId& id) const;
    bool close(const WindowId& id) const;
    bool restore(const Snapshot& original) const;
    bool restored(const Snapshot& original) const;
    Rect originalNormal(const Snapshot& original) const;

private:
    static bool editorMatches(HWND editor, const WindowId& id);
    std::wstring class_;
    DWORD integrity_{};
};

struct WindowEvent {
    DWORD type{};
    HWND window{};
    DWORD thread{}, at{};
};

class WinEventObserver {
public:
    ~WinEventObserver();
    bool start(HWND recipient, UINT message);
    void stop();
    std::vector<WindowEvent> take();

private:
    static void CALLBACK event(HWINEVENTHOOK, DWORD type, HWND window, LONG object, LONG child,
                               DWORD thread, DWORD at);
    static thread_local WinEventObserver* current_;
    std::vector<HWINEVENTHOOK> hooks_;
    std::vector<WindowEvent> queue_;
    HWND recipient_{};
    UINT message_{};
    bool notified_ = false;
};

} // namespace sidebar
