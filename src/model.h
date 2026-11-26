#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

namespace sidebar {

// Geometry is in physical screen pixels unless a parameter explicitly says DIP.
struct Rect {
    int left{}, top{}, right{}, bottom{};
    int width() const { return right - left; }
    int height() const { return bottom - top; }
    bool operator==(const Rect&) const = default;
};

inline int pixels(int dip, unsigned dpi) {
    return static_cast<int>((dip * static_cast<int>(dpi) + 48) / 96);
}

inline Rect fit(Rect rect, Rect work, int minWidth, int minHeight) {
    const int width = std::clamp(rect.width(), std::min(minWidth, work.width()), work.width());
    const int height = std::clamp(rect.height(), std::min(minHeight, work.height()), work.height());
    const int left = std::clamp(rect.left, work.left, work.right - width);
    const int top = std::clamp(rect.top, work.top, work.bottom - height);
    return {left, top, left + width, top + height};
}

struct Panes { Rect sidebar, editor; };
struct PreviewPanes { Rect editor, preview; };

inline std::optional<PreviewPanes> splitPreview(Rect full, unsigned dpi) {
    if (full.width() < 2 * pixels(240, dpi)) return std::nullopt;
    const int seam = full.left + full.width() / 2;
    return PreviewPanes{{full.left, full.top, seam, full.bottom}, {seam, full.top, full.right, full.bottom}};
}

inline Rect restoreEditorWidth(Rect half, int previousFullWidth) {
    half.right = half.left + 2 * half.width() + (previousFullWidth % 2);
    return half;
}

inline Panes splitLayout(Rect work, std::optional<Rect> floating, int widthDip, unsigned dpi) {
    const int requested = pixels(std::clamp(widthDip, 140, 360), dpi);
    const int editorMin = pixels(240, dpi);
    const Rect group = floating ? fit(*floating, work, requested + editorMin, pixels(240, dpi)) : work;
    // On a very narrow work area still leave room for both panes.
    const int width = std::min(requested, std::max(group.width() / 3, group.width() - editorMin));
    const int seam = group.left + std::clamp(width, 1, std::max(1, group.width() - 1));
    return {{group.left, group.top, seam, group.bottom}, {seam, group.top, group.right, group.bottom}};
}

inline Rect fromEditor(Rect editor, Rect work, int widthDip, unsigned dpi) {
    const int width = pixels(std::clamp(widthDip, 140, 360), dpi);
    editor.left -= width;
    return fit(editor, work, width + pixels(240, dpi), pixels(240, dpi));
}

struct Insets { int left, top, right, bottom; };

inline Insets frameInsets(Rect outer, Rect visible) {
    return {visible.left - outer.left, visible.top - outer.top,
            outer.right - visible.right, outer.bottom - visible.bottom};
}

inline Rect outerFor(Rect visible, Insets insets) {
    return {visible.left - insets.left, visible.top - insets.top,
            visible.right + insets.right, visible.bottom + insets.bottom};
}

inline Rect translated(Rect rect, int dx, int dy) {
    return {rect.left + dx, rect.top + dy, rect.right + dx, rect.bottom + dy};
}

inline Rect placementToScreen(Rect normal, Rect monitor, Rect work) {
    return translated(normal, work.left - monitor.left, work.top - monitor.top);
}

inline bool sameFrame(Rect a, Rect b, int tolerance = 3) {
    const auto within = [tolerance](int x, int y) { return x - y <= tolerance && y - x <= tolerance; };
    return within(a.left, b.left) && within(a.top, b.top) && within(a.right, b.right) && within(a.bottom, b.bottom);
}

enum class LayoutMode { Floating, FillWorkArea };

struct GroupGeometry {
    std::optional<Rect> normal;
    LayoutMode mode = LayoutMode::Floating;
    bool minimized = false;

    Panes panes(Rect work, int widthDip, unsigned dpi) const {
        return splitLayout(work, mode == LayoutMode::Floating ? normal : std::nullopt, widthDip, dpi);
    }
};

inline std::uint64_t eventTime(std::uint32_t event, std::uint64_t now) {
    // WinEvent timestamps are low 32 bits of the tick clock, and are drained promptly.
    return now - static_cast<std::uint32_t>(now - event);
}

struct RetryBudget {
    unsigned count = 0;
    std::uint64_t since = 0;
    bool take(std::uint64_t now) {
        if (now - since >= 1000 || count == 0) {
            since = now;
            count = 0;
        }
        if (count == 3) return false;
        ++count;
        return true;
    }
};

} // namespace sidebar
