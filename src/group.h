#pragma once

#include "settings.h"
#include "win32_backend.h"

namespace sidebar {

struct Tab {
    std::uint64_t key{};
    std::wstring title, label;
    bool operator==(const Tab&) const = default;
};

struct MarkdownPane {
    MarkdownSource source;
    Rect bounds;
    unsigned dpi;
};

class GroupController {
public:
    GroupController(Settings settings, Diagnostics& log);

    void scan(bool manual = false);
    void events(const std::vector<WindowEvent>& batch);
    void tick();
    bool busy() const;
    void environmentChanged();
    void sidebarMoved(Rect visible);

    void chooseEditor(std::wstring path);
    void setWidth(int dip);
    void setMarkdownPreview(bool enabled);
    void activate(std::uint64_t key);
    void close(std::uint64_t key);
    void toggleMaximize();
    void minimize();
    void showOrRestore();
    void togglePause();
    void detach(std::uint64_t key);
    void detachAll();
    void exit();

    std::vector<Tab> tabs() const;
    std::wstring status() const;
    void notice(std::wstring text);
    std::optional<Rect> sidebarRect() const;
    std::optional<MarkdownPane> markdownPane() const;
    std::optional<WindowId> activeEditor() const;
    bool hasForeground() const;
    bool foregroundIsPopup() const;
    bool hasAvailable() const;
    bool filled() const { return geometry_.mode == LayoutMode::FillWorkArea; }
    bool minimized() const { return geometry_.minimized; }
    bool paused() const { return management_ != Management::Running; }
    bool exiting() const { return exiting_; }
    bool releaseDone() const { return releases_.empty(); }
    unsigned releaseFailures() const { return releaseFailures_; }
    std::uint64_t active() const { return active_; }
    const Settings& settings() const { return settings_; }
    const std::vector<std::wstring>& choices() const { return choices_; }
    bool takeSettingsChange() { return std::exchange(settingsChanged_, false); }

private:
    enum class Management { Running, Paused, Detached };
    enum class Reason { Discovery, User, NativeMaximize, Minimize, Restore, Drag, Display, Correction, Preview };
    struct Job {
        Reason reason;
        std::uint64_t serial, started, due;
        Rect target;
        bool restoreIconic;
        unsigned placements = 0, normalizations = 0;
    };
    struct Member {
        Snapshot original;
        Observation state;
        std::uint64_t key;
        std::uint64_t registeredAt;
        std::wstring title;
        std::optional<Job> job;
        RetryBudget corrections;
        bool available = true, dirty = false, failed = false, touched = false;
        std::uint64_t closeUntil = 0;
    };
    struct Exclusion { WindowId id; std::uint64_t at; };
    struct Release { Snapshot original; std::uint64_t due; bool submitted; };
    struct Activation { std::uint64_t key, start, deadline; HWND origin; bool issued = false; };
    struct RestoreIntent { std::uint64_t key; bool user; };

    Member* byKey(std::uint64_t key);
    const Member* byKey(std::uint64_t key) const;
    Member* byWindow(HWND window);
    const Member* byWindow(HWND window) const;
    Member* firstAvailable();
    void repairActive();
    void seedLayout();
    void setMonitor(Monitor monitor, bool carryNormal);
    void rememberNormal();
    Rect fullEditorRect() const;
    Rect editorTarget() const;
    bool shouldSplitPreview() const;
    void syncPreviewLayout();
    void planLayout(Reason reason, bool restoreIconic = false);
    void planMember(Member& member, Reason reason, bool restoreIconic, std::uint64_t serial);
    void advance(Member& member, std::uint64_t now);
    void fail(Member& member, std::wstring message, bool pause);
    void restoreGroup(std::uint64_t key, bool user);
    bool modalOrMenu() const;
    void release(Member& member);
    void releaseAll();

    Settings settings_;
    Diagnostics& log_;
    Win32Backend backend_;
    std::vector<Member> members_;
    std::vector<Exclusion> excluded_;
    std::vector<Release> releases_;
    std::vector<std::wstring> choices_;
    GroupGeometry geometry_;
    std::optional<Monitor> monitor_;
    Management management_ = Management::Running;
    std::optional<Activation> activation_;
    std::optional<RestoreIntent> restoreIntent_;
    std::uint64_t active_ = 0, dragged_ = 0, finishedDrag_ = 0, generation_ = 0, serial_ = 0;
    std::uint64_t minimizeGuard_ = 0, restoreCandidate_ = 0;
    int dragFullWidth_ = 0;
    HWND foreground_{};
    bool rescan_ = false, inaccessible_ = false, settingsChanged_ = false, exiting_ = false;
    bool previewEnabled_ = false, previewSplit_ = false;
    unsigned releaseFailures_ = 0;
    std::wstring notice_;
};

} // namespace sidebar
