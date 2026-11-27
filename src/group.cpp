#include "group.h"
#include "markdown.h"

#include <cstdlib>
#include <map>

namespace sidebar {

GroupController::GroupController(Settings settings, Diagnostics& log) : settings_(std::move(settings)), log_(log) {}

GroupController::Member* GroupController::byKey(std::uint64_t key) {
    return const_cast<Member*>(std::as_const(*this).byKey(key));
}
const GroupController::Member* GroupController::byKey(std::uint64_t key) const {
    const auto it = std::ranges::find(members_, key, &Member::key);
    return it != members_.end() && it->available ? &*it : nullptr;
}
GroupController::Member* GroupController::byWindow(HWND window) {
    return const_cast<Member*>(std::as_const(*this).byWindow(window));
}
const GroupController::Member* GroupController::byWindow(HWND window) const {
    const auto it = std::ranges::find_if(members_, [window](const Member& m) { return m.original.id.hwnd == window; });
    return it != members_.end() ? &*it : nullptr;
}

GroupController::Member* GroupController::firstAvailable() {
    for (auto& member : members_) if (member.available && !member.state.iconic) return &member;
    for (auto& member : members_) if (member.available) return &member;
    return nullptr;
}

void GroupController::repairActive() {
    if (const auto actual = byWindow(backend_.rootOwner(foreground_)); actual && actual->available) active_ = actual->key;
    else if (!byKey(active_)) {
        const auto first = firstAvailable();
        active_ = first ? first->key : 0;
    }
}

void GroupController::scan(bool manual) {
    rescan_ = false;
    if (exiting_ || management_ == Management::Detached) return;
    if (manual) notice_.clear();
    if (!settings_.editor.empty() && editorPath(settings_.editor).empty()) {
        if (notice_.empty()) notice(L"找不到已配置的 Notepad4，请重新选择路径。");
        log_.write("editor_path_missing");
        return;
    }
    auto found = backend_.discover(settings_.editor);
    inaccessible_ = found.inaccessible;
    choices_.clear();
    if (settings_.editor.empty()) {
        for (const auto& item : found.windows) {
            if (std::ranges::none_of(choices_, [&](const auto& path) { return samePath(path, item.image); }))
                choices_.push_back(item.image);
        }
        if (choices_.size() != 1) return;
        settings_.editor = choices_.front();
        settingsChanged_ = true;
        choices_.clear();
    }

    std::erase_if(members_, [&](const Member& m) { return !backend_.matches(m.original.id); });
    std::erase_if(excluded_, [&](const Exclusion& e) { return !backend_.matches(e.id); });
    if (members_.empty()) {
        geometry_.minimized = false;
        restoreCandidate_ = 0;
        restoreIntent_.reset();
    }
    for (auto& member : members_) {
        const auto state = backend_.observe(member.original.id);
        const bool returned = !member.available && state.has_value();
        member.available = state.has_value();
        member.dirty = member.available;
        if (!member.available) member.job.reset();
        if (returned || manual) {
            member.failed = false;
            member.corrections = {};
        }
        if (member.available) member.title = backend_.title(member.original.id);
    }
    const auto firstNew = members_.size();
    for (auto& item : found.windows) {
        if (byWindow(item.id.hwnd) || std::ranges::any_of(excluded_, [&](const auto& e) { return e.id == item.id; }) ||
            std::ranges::any_of(releases_, [&](const auto& pending) { return pending.original.id == item.id; })) continue;
        const auto title = backend_.title(item.id);
        const auto state = item.state;
        members_.push_back({std::move(item), state, ++generation_, GetTickCount64(), title, {}, {}});
        log_.write("joined", generation_);
    }
    foreground_ = GetForegroundWindow();
    repairActive();
    if (!monitor_) seedLayout();
    else if (manual) planLayout(Reason::User);
    else if (!geometry_.minimized) {
        for (std::size_t i = firstNew; i < members_.size(); ++i) planMember(members_[i], Reason::Discovery, false, ++serial_);
    }
}

void GroupController::seedLayout() {
    const auto* member = byKey(active_);
    if (!member) return;
    const Rect basis = member->state.iconic ? backend_.originalNormal(member->original) : member->state.visible;
    monitor_ = monitorAt(basis);
    const Rect ordinary = member->state.zoomed ? backend_.originalNormal(member->original) : basis;
    if (settings_.normal && settings_.monitor == monitor_->name) geometry_.normal = settings_.normal;
    else geometry_.normal = fromEditor(ordinary, monitor_->work, settings_.width, monitor_->dpi);
    if (member->state.zoomed) geometry_.mode = LayoutMode::FillWorkArea;
    rememberNormal();
    planLayout(member->state.zoomed ? Reason::NativeMaximize : Reason::Discovery);
}

void GroupController::setMonitor(Monitor next, bool carryNormal) {
    if (carryNormal && geometry_.normal && monitor_ && (next.name != monitor_->name || next.dpi != monitor_->dpi)) {
        auto r = *geometry_.normal;
        const auto scale = [&](int value) { return MulDiv(value, static_cast<int>(next.dpi), static_cast<int>(monitor_->dpi)); };
        const int x = next.work.left + scale(r.left - monitor_->work.left);
        const int y = next.work.top + scale(r.top - monitor_->work.top);
        geometry_.normal = Rect{x, y, x + scale(r.width()), y + scale(r.height())};
    }
    monitor_ = std::move(next);
}

void GroupController::rememberNormal() {
    if (!monitor_ || !geometry_.normal) return;
    const auto panes = splitLayout(monitor_->work, geometry_.normal, settings_.width, monitor_->dpi);
    geometry_.normal = Rect{panes.sidebar.left, panes.sidebar.top, panes.editor.right, panes.editor.bottom};
    if (settings_.normal != geometry_.normal || settings_.monitor != monitor_->name) {
        settings_.normal = geometry_.normal;
        settings_.monitor = monitor_->name;
        settingsChanged_ = true;
    }
}

void GroupController::environmentChanged() {
    if (!monitor_) return;
    const auto next = monitorAt(monitor_->screen);
    if (monitor_->work == next.work && monitor_->dpi == next.dpi && monitor_->name == next.name) return;
    setMonitor(next, true);
    rememberNormal();
    planLayout(Reason::Display);
}

void GroupController::sidebarMoved(Rect visible) {
    if (exiting_ || paused() || geometry_.minimized || modalOrMenu() || !monitor_ || !geometry_.normal) return;
    const Rect old = *geometry_.normal;
    const auto next = monitorAt(visible);
    setMonitor(next, true);
    if (!filled()) {
        const auto size = *geometry_.normal;
        geometry_.normal = Rect{visible.left, visible.top, visible.left + size.width(), visible.top + size.height()};
    }
    rememberNormal();
    if (old != *geometry_.normal || filled()) planLayout(Reason::Drag);
}

void GroupController::events(const std::vector<WindowEvent>& batch) {
    if (exiting_) return;
    const auto now = GetTickCount64();
    for (const auto& event : batch) {
        const auto time = eventTime(event.at, now);
        auto* member = byWindow(event.window);
        if (event.type == EVENT_OBJECT_DESTROY) {
            const auto currentDeath = [&](const WindowId& id, std::uint64_t at) {
                return id.hwnd == event.window && id.thread == event.thread &&
                       (time > at || !backend_.matches(id));
            };
            std::erase_if(excluded_, [&](const auto& e) { return currentDeath(e.id, e.at); });
            if (member && currentDeath(member->original.id, member->registeredAt)) {
                log_.write("left", member->key);
                const auto key = member->key;
                std::erase_if(members_, [key](const Member& m) { return m.key == key; });
                if (dragged_ == key) dragged_ = 0;
                rescan_ = true;
            }
            continue;
        }
        if (!member) {
            if ((event.type == EVENT_OBJECT_CREATE || event.type == EVENT_OBJECT_SHOW || event.type == EVENT_OBJECT_UNCLOAKED) &&
                backend_.candidateClass(event.window)) rescan_ = true;
            if (event.type == EVENT_SYSTEM_FOREGROUND || event.type == EVENT_SYSTEM_MENUEND) {
                if (auto* owner = byWindow(backend_.rootOwner(event.window))) owner->dirty = true;
            }
            continue;
        }
        if (event.thread != member->original.id.thread || time < member->registeredAt) continue;
        member->dirty = true;
        if (event.type == EVENT_OBJECT_NAMECHANGE) member->title = backend_.title(member->original.id);
        if (event.type == EVENT_OBJECT_HIDE || event.type == EVENT_OBJECT_CLOAKED ||
            event.type == EVENT_OBJECT_UNCLOAKED || event.type == EVENT_OBJECT_SHOW) rescan_ = true;
        if (event.type == EVENT_SYSTEM_MOVESIZESTART && !paused() && !minimized() && member->key == active_) {
            const bool switchingPreview = member->job && member->job->reason == Reason::Preview;
            dragFullWidth_ = 0;
            if (monitor_ && (previewSplit_ || switchingPreview)) {
                const auto full = fullEditorRect();
                const auto split = splitPreview(full, monitor_->dpi);
                const auto width = switchingPreview
                    ? backend_.observe(member->original.id).value_or(member->state).visible.width() : member->state.visible.width();
                if (split && std::abs(width - split->editor.width()) < std::abs(width - full.width()))
                    dragFullWidth_ = full.width();
            }
            member->job.reset();
            dragged_ = member->key;
        }
        if (event.type == EVENT_SYSTEM_MOVESIZEEND && dragged_ == member->key) {
            finishedDrag_ = dragged_;
            dragged_ = 0;
        }
        if (event.type == EVENT_SYSTEM_MINIMIZEEND && minimized()) restoreCandidate_ = member->key;
    }
}

void GroupController::tick() {
    const auto now = GetTickCount64();
    const auto previousReleases = releases_.size();
    std::erase_if(releases_, [&](Release& pending) {
        if (!backend_.matches(pending.original.id) || backend_.restored(pending.original)) return true;
        if (now < pending.due) {
            if (!pending.submitted) pending.submitted = backend_.restore(pending.original);
            return false;
        }
        ++releaseFailures_;
        notice(L"部分窗口无法恢复原位置，请在 Notepad4 中检查。");
        log_.write("release_timeout");
        return true;
    });
    if (exiting_) return;
    if (previousReleases != releases_.size()) rescan_ = true;
    const auto previouslyActive = active_;
    if (rescan_) scan();
    foreground_ = GetForegroundWindow();
    const auto actual = byWindow(backend_.rootOwner(foreground_));
    if (actual) {
        actual->dirty = true;
        if (previewEnabled_) actual->title = backend_.title(actual->original.id);
    }
    std::uint64_t nativeMax = 0;
    bool nativeMin = false;
    for (auto& member : members_) {
        if (!member.dirty && !member.job && (!activation_ || activation_->key != member.key)) continue;
        const auto previous = member.state;
        member.dirty = false;
        const auto state = backend_.observe(member.original.id);
        member.available = state.has_value();
        if (!state) {
            member.job.reset();
            continue;
        }
        member.state = *state;
        if (paused()) continue;
        if (minimized()) {
            if (actual == &member && !state->iconic && (previous.iconic || restoreCandidate_ == member.key)) {
                restoreCandidate_ = member.key;
                // A native restore can arrive before our queued minimize was confirmed.
                if (member.job && member.job->reason == Reason::Minimize) member.job.reset();
            }
            continue;
        }
        if (member.key == previouslyActive && !previous.iconic && state->iconic) nativeMin = true;
        if (actual == &member && state->zoomed && !state->blocked && state->canLayout && dragged_ != member.key &&
            !member.failed && (!member.job || (member.job->reason != Reason::NativeMaximize && !member.job->normalizations)))
            nativeMax = member.key;
        if ((previous.blocked && !state->blocked) || (!previous.canLayout && state->canLayout)) {
            member.failed = false;
            planMember(member, Reason::Correction, false, ++serial_);
        }
        if (!member.job && !member.failed && !state->iconic && !state->blocked && monitor_ &&
            dragged_ != member.key && finishedDrag_ != member.key && !state->zoomed) {
            const auto expected = editorTarget();
            if (!sameFrame(state->visible, expected)) planMember(member, Reason::Correction, false, ++serial_);
        }
    }
    repairActive();
    if (!monitor_) seedLayout();
    if (nativeMin) minimize();
    if (minimized() && restoreCandidate_ && now >= minimizeGuard_) {
        const auto* candidate = byKey(restoreCandidate_);
        if (candidate && !candidate->state.iconic && actual == candidate && !paused()) restoreGroup(candidate->key, false);
        restoreCandidate_ = 0;
    }
    if (const auto* member = byKey(nativeMax); member && !minimized() && !paused()) {
        setMonitor(monitorOf(member->original.id.hwnd), true);
        rememberNormal();
        geometry_.mode = LayoutMode::FillWorkArea;
        log_.write("native_maximize", member->key);
        planLayout(Reason::NativeMaximize);
    }

    const bool ended = finishedDrag_ != 0;
    if (const auto* drag = byKey(ended ? finishedDrag_ : dragged_); drag && !paused() && !drag->state.iconic && !drag->state.zoomed) {
        setMonitor(monitorAt(drag->state.visible), filled());
        if (!filled()) {
            const auto editor = dragFullWidth_ ? restoreEditorWidth(drag->state.visible, dragFullWidth_) : drag->state.visible;
            geometry_.normal = fromEditor(editor, monitor_->work, settings_.width, monitor_->dpi);
        }
        if (ended) {
            rememberNormal();
            planLayout(Reason::Drag);
        }
    }
    finishedDrag_ = 0;
    if (!dragged_) dragFullWidth_ = 0;
    syncPreviewLayout();

    if (!paused()) {
        for (auto& member : members_) advance(member, now);
    }
    if (restoreIntent_) restoreGroup(restoreIntent_->key, restoreIntent_->user);
    if (activation_) {
        auto* member = byKey(activation_->key);
        if (!member) activation_.reset();
        else if (actual == member && !member->state.iconic && activation_->issued) {
            log_.write("foreground_confirmed", member->key, 0, {}, now - activation_->start);
            activation_.reset();
        } else if (foreground_ && foreground_ != activation_->origin && actual != member) {
            activation_.reset();
        } else if (now >= activation_->deadline) {
            backend_.flash(member->original.id);
            notice(L"未能切换前台，请从任务栏打开该窗口。");
            log_.write("foreground_timeout", member->key);
            activation_.reset();
        } else if (!activation_->issued && !minimized() && !member->state.iconic) {
            activation_->issued = true;
            backend_.activate(member->original.id);
        }
    }
}

bool GroupController::busy() const {
    return rescan_ || activation_ || restoreCandidate_ || restoreIntent_ || !releases_.empty() ||
           std::ranges::any_of(members_, [](const Member& m) { return m.job || m.dirty; });
}

void GroupController::planLayout(Reason reason, bool restoreIconic) {
    if (!dragged_) previewSplit_ = shouldSplitPreview();
    const auto serial = ++serial_;
    for (auto& member : members_) planMember(member, reason, restoreIconic, serial);
}

void GroupController::planMember(Member& member, Reason reason, bool restoreIconic, std::uint64_t serial) {
    if (paused() || minimized() || !monitor_ || !member.available || dragged_ == member.key ||
        (member.state.iconic && !restoreIconic)) return;
    if (reason == Reason::User || reason == Reason::Restore || reason == Reason::Drag || reason == Reason::Display ||
        reason == Reason::Preview) {
        member.failed = false;
        member.corrections = {};
    }
    if (member.failed || member.state.blocked) return;
    const auto target = editorTarget();
    if (member.job && member.job->target == target && reason == Reason::Correction) return;
    const auto now = GetTickCount64();
    if (reason == Reason::Correction && !member.corrections.take(now)) {
        fail(member, L"窗口位置持续变化，已暂停布局。可从菜单继续。", true);
        return;
    }
    member.job = Job{reason, serial, now, now, target, restoreIconic};
}

void GroupController::advance(Member& member, std::uint64_t now) {
    if (!member.job) return;
    auto& job = *member.job;
    const auto& state = member.state;
    if (state.blocked || backend_.menuOpen(member.original.id.hwnd)) {
        member.job.reset();
        return;
    }
    const bool minimizing = job.reason == Reason::Minimize;
    if ((minimizing && state.iconic) || (!minimizing && !state.iconic && !state.zoomed && sameFrame(job.target, state.visible))) {
        if (job.placements || job.normalizations) log_.write(minimizing ? "minimized" : "aligned", member.key, job.serial,
                                                             minimizing ? std::nullopt : std::optional{state.visible}, now - job.started);
        member.job.reset();
        return;
    }
    if (state.hung) {
        fail(member, L"有窗口未响应，已跳过。恢复后可刷新。", false);
        return;
    }
    if (!minimizing && !state.canLayout) {
        fail(member, L"已跳过置顶或全屏窗口，可切回普通窗口或解除管理。", false);
        return;
    }
    if (now < job.due) return;
    const auto& id = member.original.id;
    bool submitted = false;
    if (minimizing) {
        if (job.placements++ == 0) submitted = backend_.minimize(id);
    } else if (state.zoomed || state.iconic) {
        if (state.iconic && !job.restoreIconic) {
            member.job.reset();
            return;
        }
        if (job.normalizations++ < 2) submitted = backend_.normalize(id);
    } else {
        if (job.placements < 3) submitted = backend_.move(id, job.target);
        ++job.placements;
    }
    if (!submitted) {
        const bool conflict = !minimizing && job.placements > 3;
        fail(member, conflict ? L"窗口无法对齐，已暂停布局。可调整大小后继续。" : L"有窗口未完成操作，可刷新或解除管理。", conflict);
        return;
    }
    member.touched = true;
    job.due = now + (minimizing ? 550 : 165);
}

void GroupController::fail(Member& member, std::wstring message, bool pause) {
    log_.write("layout_failed", member.key, member.job ? member.job->serial : 0);
    member.failed = true;
    member.job.reset();
    if (pause) {
        management_ = Management::Paused;
        for (auto& item : members_) item.job.reset();
    }
    notice(std::move(message));
}

bool GroupController::modalOrMenu() const {
    return std::ranges::any_of(members_, [&](const Member& member) {
        const auto state = backend_.observe(member.original.id);
        return state && (state->blocked || backend_.menuOpen(member.original.id.hwnd));
    });
}

void GroupController::chooseEditor(std::wstring path) {
    path = editorPath(path);
    if (path.empty()) {
        notice(L"请选择有效的 Notepad4 可执行文件。");
        return;
    }
    if (!samePath(path, settings_.editor)) {
        releaseAll();
        excluded_.clear();
        settings_.editor = std::move(path);
        settings_.monitor.clear();
        settings_.normal.reset();
        settingsChanged_ = true;
    }
    management_ = Management::Running;
    scan(true);
}

void GroupController::setWidth(int dip) {
    if (modalOrMenu()) return notice(L"请先处理 Notepad4 的对话框或菜单。");
    settings_.width = std::clamp(dip, 140, 360);
    settingsChanged_ = true;
    rememberNormal();
    planLayout(Reason::User);
}

void GroupController::setMarkdownPreview(bool enabled) {
    previewEnabled_ = enabled;
    syncPreviewLayout();
}

void GroupController::activate(std::uint64_t key) {
    auto* member = byKey(key);
    if (!member || exiting_) return;
    const auto current = backend_.observe(member->original.id);
    if (!current) return;
    notice_.clear();
    if (current->hung) return notice(L"该窗口未响应，请稍后重试。");
    if (backend_.menuOpen(member->original.id.hwnd)) return notice(L"请先关闭 Notepad4 的菜单。");
    const auto now = GetTickCount64();
    activation_ = Activation{key, now, now + 1100, GetForegroundWindow()};
    log_.write("activate_requested", key);
    member->state = *current;
    if (current->blocked) notice(L"请先处理 Notepad4 的对话框。");
    if (minimized() && !paused()) restoreGroup(key, true);
    else if (current->iconic) {
        if (paused()) backend_.normalize(member->original.id);
        else planMember(*member, Reason::Restore, true, ++serial_);
    } else {
        activation_->issued = true;
        backend_.activate(member->original.id);
    }
}

void GroupController::close(std::uint64_t key) {
    auto* member = byKey(key);
    if (!member || exiting_ || member->closeUntil > GetTickCount64()) return;
    const auto state = backend_.observe(member->original.id);
    if (!state || state->blocked || state->hung || backend_.menuOpen(member->original.id.hwnd)) {
        notice(L"暂不能关闭该标签，请先处理原窗口的对话框或等待窗口响应。");
        return;
    }
    if (!state->iconic) backend_.activate(member->original.id);
    if (!backend_.close(member->original.id)) return notice(L"关闭请求未送达，可从 Notepad4 中关闭窗口。");
    member->closeUntil = GetTickCount64() + 1000;
    log_.write("close_requested", key);
}

void GroupController::toggleMaximize() {
    if (paused() || minimized() || !monitor_) return;
    if (modalOrMenu()) return notice(L"请先处理 Notepad4 的对话框或菜单。");
    notice_.clear();
    geometry_.mode = filled() ? LayoutMode::Floating : LayoutMode::FillWorkArea;
    log_.write(filled() ? "fill_requested" : "floating_requested");
    planLayout(Reason::User);
}

void GroupController::minimize() {
    if (paused() || minimized() || !hasAvailable()) return;
    if (modalOrMenu()) return notice(L"请先处理 Notepad4 的对话框或菜单。");
    notice_.clear();
    activation_.reset();
    geometry_.minimized = true;
    dragged_ = 0;
    const auto now = GetTickCount64();
    minimizeGuard_ = now + 360;
    const auto serial = ++serial_;
    log_.write("group_minimize", active_, serial);
    for (auto& member : members_) {
        if (member.available) member.job = Job{Reason::Minimize, serial, now, now, {}, false};
    }
}

void GroupController::restoreGroup(std::uint64_t key, bool user) {
    if (std::ranges::any_of(members_, [](const Member& m) { return m.job && m.job->reason == Reason::Minimize; })) {
        restoreIntent_ = RestoreIntent{key, user};
        return;
    }
    restoreIntent_.reset();
    geometry_.minimized = false;
    restoreCandidate_ = 0;
    active_ = key;
    log_.write(user ? "group_restore_user" : "group_restore_member", key);
    if (!monitor_) seedLayout();
    planLayout(Reason::Restore, true);
}

void GroupController::showOrRestore() {
    repairActive();
    if (active_) activate(active_);
}

void GroupController::togglePause() {
    if (management_ == Management::Running) {
        management_ = Management::Paused;
        for (auto& member : members_) member.job.reset();
        dragged_ = 0;
    } else {
        management_ = Management::Running;
        scan(true);
    }
    notice_.clear();
}

void GroupController::release(Member& member) {
    if (!member.touched || !backend_.matches(member.original.id)) return;
    const auto submitted = backend_.restore(member.original);
    releases_.push_back({member.original, GetTickCount64() + (exiting_ || submitted ? 850 : 4500), submitted});
}

void GroupController::detach(std::uint64_t key) {
    auto* member = byKey(key);
    if (!member) return;
    release(*member);
    excluded_.push_back({member->original.id, GetTickCount64()});
    std::erase_if(members_, [key](const Member& m) { return m.key == key; });
    if (dragged_ == key) dragged_ = 0;
    repairActive();
}

void GroupController::releaseAll() {
    releaseFailures_ = 0;
    for (auto& member : members_) release(member);
    members_.clear();
    activation_.reset();
    restoreIntent_.reset();
    active_ = dragged_ = finishedDrag_ = restoreCandidate_ = 0;
    dragFullWidth_ = 0;
    previewSplit_ = false;
    geometry_ = {};
    monitor_.reset();
}

void GroupController::detachAll() {
    management_ = Management::Detached;
    notice_.clear();
    releaseAll();
}

void GroupController::exit() {
    exiting_ = true;
    releaseAll();
}

std::vector<Tab> GroupController::tabs() const {
    std::map<std::wstring, unsigned> total, occurrence;
    for (const auto& member : members_) if (member.available) ++total[member.title];
    std::vector<Tab> tabs;
    for (const auto& member : members_) {
        if (!member.available) continue;
        auto label = member.title.empty() ? L"（无标题）" : member.title;
        if (total[member.title] > 1) label += L" [" + std::to_wstring(++occurrence[member.title]) + L"]";
        tabs.push_back({member.key, member.title, std::move(label)});
    }
    return tabs;
}

std::wstring GroupController::status() const {
    if (!notice_.empty()) return notice_;
    if (management_ == Management::Detached) return L"已解除管理。可从菜单重新接管。";
    if (paused()) return L"布局已暂停。";
    if (inaccessible_) return L"已跳过权限较高或无法验证的窗口。";
    if (choices_.size() > 1) return L"找到多个 Notepad4 路径，请从菜单选择。";
    if (settings_.editor.empty()) return L"打开 Notepad4 或从菜单选择程序。";
    if (!hasAvailable()) return L"等待 Notepad4 打开窗口。";
    if (std::ranges::any_of(members_, [](const Member& m) { return m.available && m.state.blocked; }))
        return L"请先处理 Notepad4 的对话框。";
    const auto* member = byKey(active_);
    if (previewEnabled_ && member && monitor_ && !markdownDocument(member->title).empty() &&
        !splitPreview(fullEditorRect(), monitor_->dpi)) return L"扩大编辑区域后可显示预览。";
    return L"";
}

void GroupController::notice(std::wstring text) { notice_ = std::move(text); }

std::optional<Rect> GroupController::sidebarRect() const {
    if (!monitor_ || !hasAvailable() || paused() || minimized()) return std::nullopt;
    return geometry_.panes(monitor_->work, settings_.width, monitor_->dpi).sidebar;
}

Rect GroupController::fullEditorRect() const {
    return geometry_.panes(monitor_->work, settings_.width, monitor_->dpi).editor;
}

Rect GroupController::editorTarget() const {
    const auto full = fullEditorRect();
    if (previewSplit_) {
        if (const auto split = splitPreview(full, monitor_->dpi)) return split->editor;
    }
    return full;
}

bool GroupController::shouldSplitPreview() const {
    const auto* member = previewEnabled_ ? byKey(active_) : nullptr;
    return member && monitor_ && member->state.canLayout && !markdownDocument(member->title).empty() &&
           splitPreview(fullEditorRect(), monitor_->dpi).has_value();
}

void GroupController::syncPreviewLayout() {
    if (!dragged_ && shouldSplitPreview() != previewSplit_) planLayout(Reason::Preview);
}

std::optional<MarkdownPane> GroupController::markdownPane() const {
    if (!previewSplit_ || paused() || minimized() || exiting() || dragged_ || !monitor_) return std::nullopt;
    const auto* member = byKey(active_);
    if (!member || member->state.blocked || member->state.iconic || member->state.zoomed) return std::nullopt;
    const auto split = splitPreview(fullEditorRect(), monitor_->dpi);
    const auto document = markdownDocument(member->title);
    if (!split || document.empty() || !sameFrame(member->state.visible, split->editor)) return std::nullopt;
    return MarkdownPane{{member->original.id, member->key, std::wstring(document)}, split->preview, monitor_->dpi};
}

bool GroupController::hasForeground() const {
    const auto member = byWindow(backend_.rootOwner(foreground_));
    return member && member->available && !member->state.iconic;
}

std::optional<WindowId> GroupController::activeEditor() const {
    const auto* member = byKey(active_);
    if (!member || !member->available || member->state.iconic || member->state.blocked) return std::nullopt;
    return member->original.id;
}

bool GroupController::foregroundIsPopup() const {
    return foreground_ != backend_.rootOwner(foreground_) || backend_.menuOpen(foreground_);
}

bool GroupController::hasAvailable() const {
    return std::ranges::any_of(members_, [](const Member& member) { return member.available; });
}

} // namespace sidebar
