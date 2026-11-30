#include "mermaid_picture.h"

#include <mermaid.h>
#include <windows.h>
#include <ole2.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <memory>
#include <vector>

namespace sidebar {
namespace {

namespace gdi = Gdiplus;

struct DrawingSession {
    ULONG_PTR token{};

    DrawingSession() {
        gdi::GdiplusStartupInput input;
        input.SuppressExternalCodecs = TRUE;
        if (gdi::GdiplusStartup(&token, &input, nullptr) != gdi::Ok) token = 0;
    }
    ~DrawingSession() { if (token) gdi::GdiplusShutdown(token); }
};

std::wstring wideLabel(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int size = static_cast<int>(utf8.size());
    std::wstring label(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), size, nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), size, label.data(), static_cast<int>(label.size()));
    return label;
}

struct Label {
    std::wstring text;
    mermaid::Size size;
};

Label measure(gdi::Graphics& graphics, const gdi::Font& font, const gdi::StringFormat& format, std::string_view source) {
    Label label{wideLabel(source), {}};
    gdi::RectF size;
    if (!label.text.empty() && graphics.MeasureString(label.text.data(), static_cast<int>(label.text.size()),
            &font, gdi::PointF{}, &format, &size) == gdi::Ok) label.size = {size.Width, size.Height};
    return label;
}

gdi::Color color(Color value) { return {255, value.red, value.green, value.blue}; }

gdi::Color color(mermaid::Color value) {
    return gdi::Color((static_cast<DWORD>(std::lround(value.alpha * 255.0f)) << 24) | value.rgb);
}

gdi::RectF rect(mermaid::Rect value) {
    return {value.left, value.top, value.right - value.left, value.bottom - value.top};
}

void drawLabel(gdi::Graphics& graphics, const gdi::Font& font, const gdi::StringFormat& format,
               const Label& label, const gdi::RectF& area, gdi::Color ink) {
    if (label.text.empty()) return;
    const gdi::SolidBrush brush(ink);
    graphics.DrawString(label.text.data(), static_cast<int>(label.text.size()), &font, area, &format, &brush);
}

void shapePath(gdi::GraphicsPath& path, const gdi::RectF& area, mermaid::NodeShape shape) {
    const float left = area.X, right = area.GetRight(), top = area.Y, bottom = area.GetBottom();
    const float x = area.X + area.Width / 2, y = area.Y + area.Height / 2;
    switch (shape) {
    case mermaid::NodeShape::Circle:
        path.AddEllipse(area);
        break;
    case mermaid::NodeShape::RoundedRectangle:
    case mermaid::NodeShape::Stadium: {
        const float diameter = shape == mermaid::NodeShape::Stadium ? std::min(area.Height, area.Width) : 12.0f;
        path.AddArc(left, top, diameter, diameter, 180, 90);
        path.AddArc(right - diameter, top, diameter, diameter, 270, 90);
        path.AddArc(right - diameter, bottom - diameter, diameter, diameter, 0, 90);
        path.AddArc(left, bottom - diameter, diameter, diameter, 90, 90);
        path.CloseFigure();
        break;
    }
    case mermaid::NodeShape::Diamond: {
        const gdi::PointF points[]{{left, y}, {x, top}, {right, y}, {x, bottom}};
        path.AddPolygon(points, static_cast<INT>(std::size(points)));
        break;
    }
    case mermaid::NodeShape::Hexagon: {
        const float inset = std::min(12.0f, area.Width / 4);
        const gdi::PointF points[]{{left, y}, {left + inset, top}, {right - inset, top},
                                  {right, y}, {right - inset, bottom}, {left + inset, bottom}};
        path.AddPolygon(points, static_cast<INT>(std::size(points)));
        break;
    }
    case mermaid::NodeShape::Asymmetric: {
        const gdi::PointF points[]{{left, top}, {right, top}, {right, bottom}, {left, bottom},
                                  {left + mermaid::leftNotch(shape, area.Height), y}};
        path.AddPolygon(points, static_cast<INT>(std::size(points)));
        break;
    }
    case mermaid::NodeShape::Rectangle:
        path.AddRectangle(area);
        break;
    }
}

void drawShape(gdi::Graphics& graphics, const gdi::RectF& area, mermaid::NodeShape shape,
               const mermaid::Style& style, Color background, Color outline) {
    const gdi::SolidBrush fill(style.hasFill ? color(style.fill) : color(background));
    const float width = style.hasStrokeWidth ? std::clamp(style.strokeWidth, 0.0f, 5.0f) : 1.2f;
    const gdi::Pen pen(style.hasStroke ? color(style.stroke) : color(outline), width);
    gdi::GraphicsPath path;
    shapePath(path, area, shape);
    graphics.FillPath(&fill, &path);
    if (width > 0) graphics.DrawPath(&pen, &path);
}

void arrow(gdi::Graphics& graphics, const gdi::Brush& brush, gdi::PointF tip, gdi::PointF previous) {
    const float dx = tip.X - previous.X, dy = tip.Y - previous.Y;
    const float length = std::hypot(dx, dy);
    if (length < 0.1f) return;
    const float x = dx / length, y = dy / length;
    const gdi::PointF points[]{tip, {tip.X - 8 * x + 4 * y, tip.Y - 8 * y - 4 * x},
                                   {tip.X - 8 * x - 4 * y, tip.Y - 8 * y + 4 * x}};
    graphics.FillPolygon(&brush, points, static_cast<INT>(std::size(points)));
}

void drawEdge(gdi::Graphics& graphics, const mermaid::Edge& edge, const mermaid::EdgeRoute& route, Color ink) {
    std::vector<gdi::PointF> points;
    for (const auto point : route.points) {
        if (points.empty() || points.back().X != point.x || points.back().Y != point.y) points.emplace_back(point.x, point.y);
    }
    if (points.size() < 2) return;
    gdi::Pen pen(color(ink), 1.4f * edge.strokeScale);
    pen.SetLineJoin(gdi::LineJoinRound);
    if (edge.dashed) pen.SetDashStyle(gdi::DashStyleDash);
    graphics.DrawLines(&pen, points.data(), static_cast<INT>(points.size()));
    const gdi::SolidBrush brush(color(ink));
    if (edge.directed) arrow(graphics, brush, points.back(), points[points.size() - 2]);
    if (edge.bidirectional) arrow(graphics, brush, points.front(), points[1]);
}

std::string metafileRtf(gdi::Metafile& metafile, int widthDip, int heightDip) {
    const std::unique_ptr<std::remove_pointer_t<HENHMETAFILE>, decltype(&DeleteEnhMetaFile)> drawing(
        metafile.GetHENHMETAFILE(), DeleteEnhMetaFile);
    if (!drawing) return {};
    const auto count = GetEnhMetaFileBits(drawing.get(), 0, nullptr);
    if (count == 0 || count > 256 * 1024) return {};
    std::vector<BYTE> data(count);
    if (GetEnhMetaFileBits(drawing.get(), count, data.data()) != count) return {};

    std::string out = "{\\pict\\emfblip\\picw" + std::to_string(widthDip) +
        "\\pich" + std::to_string(heightDip) + "\\picwgoal" + std::to_string(widthDip * 15) +
        "\\pichgoal" + std::to_string(heightDip * 15) + '\n';
    out.reserve(out.size() + data.size() * 2 + 1);
    constexpr char hex[] = "0123456789abcdef";
    for (const auto byte : data) {
        out += hex[byte >> 4];
        out += hex[byte & 15];
    }
    out += '}';
    return out;
}

} // namespace

std::string mermaidPicture(std::wstring_view source, int widthDip, Appearance appearance) {
    if (source.empty() || source.size() > 16 * 1024 || widthDip < 100) return {};
    const int length = static_cast<int>(source.size());
    const int utf8Length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, source.data(), length, nullptr, 0, nullptr, nullptr);
    if (!utf8Length) return {};
    std::string utf8(static_cast<std::size_t>(utf8Length), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, source.data(), length, utf8.data(), utf8Length, nullptr, nullptr);
    const auto parsed = mermaid::parse(utf8);
    const auto& diagram = parsed.diagram;
    if (!parsed.success || diagram.nodes.size() > 100 || diagram.edges.size() > 200 || diagram.subgraphs.size() > 20) return {};

    static const DrawingSession drawing;
    if (!drawing.token) return {};
    const gdi::Font nodeFont(L"Segoe UI", 16, gdi::FontStyleRegular, gdi::UnitPixel);
    const gdi::Font detailFont(L"Segoe UI", 14, gdi::FontStyleRegular, gdi::UnitPixel);
    gdi::StringFormat format(gdi::StringFormatFlagsNoWrap | gdi::StringFormatFlagsNoClip);
    format.SetAlignment(gdi::StringAlignmentCenter);
    format.SetLineAlignment(gdi::StringAlignmentCenter);
    gdi::Bitmap sizingSurface(1, 1, PixelFormat32bppPARGB);
    gdi::Graphics sizing(&sizingSurface);
    sizing.SetPageUnit(gdi::UnitPixel);
    auto options = mermaid::drawingOptions(1);
    options.rankGap = 52;
    std::vector<Label> nodes, groups, edges;
    std::vector<mermaid::Size> nodeSizes;
    for (const auto& node : diagram.nodes) {
        const auto& label = nodes.emplace_back(measure(sizing, nodeFont, format, node.label));
        const auto shape = node.shape;
        float width = std::max(64.0f, label.size.width + 26), height = std::max(36.0f, label.size.height + 16);
        if (shape == mermaid::NodeShape::Diamond) { width *= 1.6f; height *= 1.6f; }
        if (shape == mermaid::NodeShape::Circle) width = height = std::hypot(width, height);
        if (shape == mermaid::NodeShape::Asymmetric) width += mermaid::leftNotch(shape, height);
        nodeSizes.push_back({width, height});
    }
    for (const auto& group : diagram.subgraphs) {
        const auto& label = groups.emplace_back(measure(sizing, detailFont, format, group.label));
        options.groupTitle = std::max(options.groupTitle, label.size.height + 4);
        options.groupTitles.push_back(label.size.width + 2 * options.groupPad);
    }
    for (const auto& edge : diagram.edges) {
        const auto& label = edges.emplace_back(measure(sizing, detailFont, format, edge.label));
        options.edgeLabels.push_back(label.text.empty() ? label.size : mermaid::Size{label.size.width + 8, label.size.height + 4});
    }

    const auto layout = mermaid::layout(diagram, nodeSizes, options);
    const auto placed = mermaid::place(diagram, layout, options, 0, 0);
    if (placed.nodes.empty()) return {};
    mermaid::Rect extent = placed.nodes.front();
    const auto include = [&](mermaid::Rect area) {
        if (mermaid::isEmpty(area)) return;
        extent.left = std::min(extent.left, area.left);
        extent.top = std::min(extent.top, area.top);
        extent.right = std::max(extent.right, area.right);
        extent.bottom = std::max(extent.bottom, area.bottom);
    };
    for (const auto area : placed.nodes) include(area);
    for (const auto area : placed.groups) include(area);
    for (const auto& route : placed.edges) {
        for (const auto point : route.points) include({point.x, point.y, point.x, point.y});
        if (route.hasLabel) include(route.label);
    }
    constexpr float padding = 10;
    const float width = extent.right - extent.left + 2 * padding, height = extent.bottom - extent.top + 2 * padding;
    const float fit = std::min({1.0f, static_cast<float>(std::min(widthDip, 1400)) / width, 1600.0f / height});
    if (fit < 0.45f) return {};
    const int displayWidth = static_cast<int>(std::ceil(width * fit)), displayHeight = static_cast<int>(std::ceil(height * fit));
    const HDC screen = GetDC(nullptr);
    if (!screen) return {};
    gdi::Metafile metafile(screen, gdi::Rect{0, 0, displayWidth, displayHeight},
                           gdi::MetafileFrameUnitPixel, gdi::EmfTypeEmfPlusDual);
    ReleaseDC(nullptr, screen);
    {
        gdi::Graphics graphics(&metafile);
        if (graphics.GetLastStatus() != gdi::Ok) return {};
        const auto colors = palette(appearance);
        graphics.Clear(color(colors.canvas));
        graphics.SetPageUnit(gdi::UnitPixel);
        graphics.SetSmoothingMode(gdi::SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(gdi::TextRenderingHintAntiAliasGridFit);
        const gdi::Matrix transform(fit, 0, 0, fit, (padding - extent.left) * fit, (padding - extent.top) * fit);
        graphics.SetTransform(&transform);

        for (std::size_t i = 0; i < placed.groups.size(); ++i) {
            if (mermaid::isEmpty(placed.groups[i])) continue;
            auto area = rect(placed.groups[i]);
            const auto& style = diagram.subgraphs[i].style;
            drawShape(graphics, area, mermaid::NodeShape::Rectangle, style, colors.surface, colors.border);
            area.Height = options.groupTitle;
            drawLabel(graphics, detailFont, format, groups[i], area, style.hasText ? color(style.text) : color(colors.text));
        }
        for (std::size_t i = 0; i < placed.edges.size(); ++i) drawEdge(graphics, diagram.edges[i], placed.edges[i], colors.secondary);
        for (std::size_t i = 0; i < placed.nodes.size(); ++i) {
            auto area = rect(placed.nodes[i]);
            const auto& node = diagram.nodes[i];
            drawShape(graphics, area, node.shape, node.style, colors.code, colors.link);
            const float notch = mermaid::leftNotch(node.shape, area.Height);
            area.X += notch;
            area.Width -= notch;
            drawLabel(graphics, nodeFont, format, nodes[i], area, node.style.hasText ? color(node.style.text) : color(colors.text));
        }
        const gdi::SolidBrush back(color(colors.canvas));
        for (std::size_t i = 0; i < placed.edges.size(); ++i) {
            const auto& route = placed.edges[i];
            if (!route.hasLabel) continue;
            const auto area = rect(route.label);
            graphics.FillRectangle(&back, area);
            drawLabel(graphics, detailFont, format, edges[i], area, color(colors.text));
        }
    }
    return metafileRtf(metafile, displayWidth, displayHeight);
}

} // namespace sidebar
