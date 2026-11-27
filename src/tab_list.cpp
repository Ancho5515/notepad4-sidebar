#include "tab_list.h"
#include "model.h"

#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace sidebar {
namespace {
constexpr wchar_t tabListClass[] = L"Notepad4Sidebar.TabList";

D2D1_COLOR_F paintColor(Color color) {
    return D2D1::ColorF(color.red / 255.0f, color.green / 255.0f, color.blue / 255.0f);
}

TOOLINFOW tabTool(HWND owner, HWND button) {
    TOOLINFOW info{};
    info.cbSize = sizeof(info);
    info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    info.hwnd = owner;
    info.uId = reinterpret_cast<UINT_PTR>(button);
    info.lpszText = LPSTR_TEXTCALLBACKW;
    return info;
}
} // namespace

HWND TabList::create(HWND parent, UINT id) {
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(writer_.GetAddressOf()))) ||
        FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, painter_.GetAddressOf()))) return nullptr;
    const auto instance = GetModuleHandleW(nullptr);
    const WNDCLASSW wc{0, procedure, 0, 0, instance, nullptr, LoadCursorW(nullptr, IDC_ARROW), nullptr, nullptr, tabListClass};
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return nullptr;
    const auto window = CreateWindowExW(WS_EX_CLIENTEDGE | WS_EX_CONTROLPARENT, tabListClass, L"文档标签",
                           WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_VSCROLL, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance, this);
    if (window) tooltip_ = CreateWindowExW(WS_EX_TOOLWINDOW, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, window, nullptr, instance, nullptr);
    return window;
}

void TabList::setFont(const LOGFONTW& font, UINT dpi) {
    const float height = static_cast<float>(std::max(1L, std::abs(font.lfHeight)));
    if (FAILED(writer_->CreateTextFormat(font.lfFaceName, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, height, L"", format_.ReleaseAndGetAddressOf()))) return;
    format_->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);
    padX_ = pixels(7, dpi);
    padY_ = pixels(5, dpi);
    gap_ = pixels(2, dpi);
    lineStep_ = pixels(18, dpi);
    if (tooltip_) SendMessageW(tooltip_, TTM_SETMAXTIPWIDTH, 0, pixels(600, dpi));
    layout(scroll_);
}

void TabList::setAppearance(Appearance appearance) {
    appearance_ = appearance;
    if (window_) RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

void TabList::update(std::vector<Tab> tabs, std::uint64_t active) {
    const bool changed = tabs_ != tabs;
    if (!changed && active_ == active) return;
    if (changed) {
        const auto top = std::ranges::find_if(rows_, [&](const Row& row) { return row.top + row.height > scroll_; });
        const auto anchor = top == rows_.end() ? 0 : tabs_[top - rows_.begin()].key;
        const int offset = top == rows_.end() ? 0 : scroll_ - top->top;
        auto labels = tabLabels(tabs);
        while (rows_.size() > tabs.size()) {
            auto tip = tabTool(window_, rows_.back().button);
            SendMessageW(tooltip_, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&tip));
            DestroyWindow(rows_.back().button);
            rows_.pop_back();
        }
        for (std::size_t i = 0; i < tabs.size(); ++i) {
            if (i == rows_.size()) {
                auto& row = rows_.emplace_back();
                row.button = CreateWindowExW(0, WC_BUTTONW, tabs[i].label.c_str(),
                    WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | BS_NOTIFY, 0, 0, 0, 0, window_,
                    reinterpret_cast<HMENU>(i + 1), nullptr, nullptr);
                SetWindowSubclass(row.button, buttonProcedure, 1, reinterpret_cast<DWORD_PTR>(this));
                if (row.button && tooltip_) {
                    auto tip = tabTool(window_, row.button);
                    SendMessageW(tooltip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tip));
                }
            } else if (i >= tabs_.size() || tabs_[i].label != tabs[i].label) {
                SetWindowTextW(rows_[i].button, tabs[i].label.c_str());
            }
            rows_[i].label = std::move(labels[i]);
        }
        tabs_ = std::move(tabs);
        layout(scroll_);
        const auto found = std::ranges::find(tabs_, anchor, &Tab::key);
        if (found != tabs_.end()) {
            const auto& row = rows_[found - tabs_.begin()];
            scrollTo(row.top + std::min(offset, std::max(0, row.height - 1)));
        }
    }
    const bool selectionChanged = active_ != active;
    active_ = active;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const auto button = rows_[i].button;
        const auto style = GetWindowLongPtrW(button, GWL_STYLE);
        const bool selected = tabs_[i].key == active_;
        const auto next = selected ? style | WS_TABSTOP : style & ~static_cast<LONG_PTR>(WS_TABSTOP);
        if (next != style) SetWindowLongPtrW(button, GWL_STYLE, next);
        if (selected && selectionChanged) reveal(rows_[i]);
        if (changed || next != style) InvalidateRect(button, nullptr, FALSE);
    }
}

void TabList::layout(int scroll) {
    if (!format_) return;
    RECT client{};
    GetClientRect(window_, &client);
    width_ = client.right;
    const auto available = static_cast<float>(std::max(1, width_ - 2 * padX_));
    const auto measure = [&](std::wstring_view text, Microsoft::WRL::ComPtr<IDWriteTextLayout>& layout) {
        layout.Reset();
        return !text.empty() && SUCCEEDED(writer_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()),
                                                format_.Get(), available, 32768.0f, layout.GetAddressOf()));
    };
    const auto height = [](IDWriteTextLayout* layout) {
        DWRITE_TEXT_METRICS metrics{};
        return layout && SUCCEEDED(layout->GetMetrics(&metrics)) ? static_cast<int>(std::ceil(metrics.height)) : 0;
    };
    totalHeight_ = 0;
    for (auto& row : rows_) {
        if (measure(row.label.name, row.name)) {
            row.name->SetFontWeight(DWRITE_FONT_WEIGHT_SEMI_BOLD, {0, static_cast<UINT32>(row.label.name.size())});
        }
        if (measure(row.label.directory, row.directory)) {
            for (const auto range : row.label.differences) {
                row.directory->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, {static_cast<UINT32>(range.start), static_cast<UINT32>(range.length)});
            }
        }
        row.top = totalHeight_;
        row.nameHeight = std::max(lineStep_, height(row.name.Get()));
        row.height = row.nameHeight + 2 * padY_ + 1;
        if (row.directory) row.height += gap_ + height(row.directory.Get());
        totalHeight_ += row.height;
    }
    scrollTo(scroll);
}

int TabList::viewHeight() const {
    RECT client{};
    GetClientRect(window_, &client);
    return client.bottom;
}

void TabList::scrollTo(int position) {
    const int height = viewHeight();
    scroll_ = std::clamp(position, 0, std::max(0, totalHeight_ - height));
    SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL,
                    0, std::max(totalHeight_ - 1, 0), static_cast<UINT>(height), scroll_, 0};
    SetScrollInfo(window_, SB_VERT, &info, TRUE);
    auto placement = rows_.empty() ? nullptr : BeginDeferWindowPos(static_cast<int>(rows_.size()));
    for (const auto& row : rows_) {
        if (!placement) break;
        placement = DeferWindowPos(placement, row.button, nullptr, 0, row.top - scroll_, width_, row.height,
                                   SWP_NOACTIVATE | SWP_NOZORDER);
    }
    if (placement) EndDeferWindowPos(placement);
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

void TabList::reveal(const Row& row) {
    const int visible = viewHeight();
    if (row.top + row.height <= scroll_ || row.top >= scroll_ + visible) scrollTo(row.top);
    else if (row.height <= visible && row.top < scroll_) scrollTo(row.top);
    else if (row.height <= visible && row.top + row.height > scroll_ + visible) scrollTo(row.top + row.height - visible);
}

bool TabList::prepareTarget() {
    if (target_) return true;
    const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
    const bool ready = SUCCEEDED(painter_->CreateDCRenderTarget(&properties, target_.GetAddressOf())) &&
           SUCCEEDED(target_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), text_.ReleaseAndGetAddressOf())) &&
           SUCCEEDED(target_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), directory_.ReleaseAndGetAddressOf())) &&
           SUCCEEDED(target_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), difference_.ReleaseAndGetAddressOf()));
    if (!ready) target_.Reset();
    return ready;
}

void TabList::draw(const DRAWITEMSTRUCT& item) {
    const auto i = index(item.hwndItem);
    if (i < 0 || static_cast<std::size_t>(i) >= tabs_.size()) return;
    const auto& row = rows_[i];
    const auto colors = palette(appearance_);
    const auto bg = tabs_[i].key == active_ ? colors.selection : colors.canvas;
    const auto dc = item.hDC;
    const auto stock = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, bg.value());
    FillRect(dc, &item.rcItem, stock);
    RECT clip{}, painted{};
    GetClipBox(dc, &clip);
    if (IntersectRect(&painted, &clip, &item.rcItem) && row.name && prepareTarget() &&
        SUCCEEDED(target_->BindDC(dc, &painted))) {
        text_->SetColor(paintColor(colors.text));
        directory_->SetColor(paintColor(colors.secondary));
        difference_->SetColor(paintColor(colors.link));
        const float x = static_cast<float>(padX_ - painted.left), y = static_cast<float>(padY_ - painted.top);
        target_->BeginDraw();
        target_->Clear(paintColor(bg));
        target_->DrawTextLayout({x, y}, row.name.Get(), text_.Get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        if (row.directory) {
            for (const auto range : row.label.differences) {
                row.directory->SetDrawingEffect(difference_.Get(), {static_cast<UINT32>(range.start), static_cast<UINT32>(range.length)});
            }
            target_->DrawTextLayout({x, y + row.nameHeight + gap_}, row.directory.Get(), directory_.Get(),
                                    D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        }
        if (FAILED(target_->EndDraw())) target_.Reset();
    }
    if (static_cast<std::size_t>(i) + 1 < rows_.size()) {
        RECT divider{item.rcItem.left, item.rcItem.bottom - 1, item.rcItem.right, item.rcItem.bottom};
        SetDCBrushColor(dc, colors.border.value());
        FillRect(dc, &divider, stock);
    }
    if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
        auto rect = item.rcItem;
        InflateRect(&rect, -2, -2);
        DrawFocusRect(dc, &rect);
    }
}

int TabList::index(HWND button) const {
    if (!button || GetParent(button) != window_) return -1;
    const int i = GetDlgCtrlID(button) - 1;
    return i >= 0 && static_cast<std::size_t>(i) < rows_.size() && rows_[i].button == button ? i : -1;
}

void TabList::activate(int i) const {
    if (i >= 0 && static_cast<std::size_t>(i) < tabs_.size()) PostMessageW(GetParent(window_), tabActivateMessage, tabs_[i].key, 0);
}

LRESULT CALLBACK TabList::procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_NCCREATE) {
        const auto create = reinterpret_cast<const CREATESTRUCTW*>(l);
        auto* self = static_cast<TabList*>(create->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    const auto self = reinterpret_cast<TabList*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->message(message, w, l) : DefWindowProcW(window, message, w, l);
}

LRESULT CALLBACK TabList::buttonProcedure(HWND button, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
    const auto self = reinterpret_cast<TabList*>(data);
    if (message == WM_GETDLGCODE) {
        const auto code = DefSubclassProc(button, message, w, l) | DLGC_WANTARROWS;
        return w == VK_RETURN ? code | DLGC_WANTMESSAGE : code;
    }
    if (message == WM_KEYDOWN) {
        const int i = self->index(button);
        const int last = static_cast<int>(self->rows_.size()) - 1;
        if (i < 0) return DefSubclassProc(button, message, w, l);
        switch (w) {
        case VK_UP: SetFocus(self->rows_[std::max(0, i - 1)].button); return 0;
        case VK_DOWN: SetFocus(self->rows_[std::min(i + 1, last)].button); return 0;
        case VK_HOME: SetFocus(self->rows_.front().button); return 0;
        case VK_END: SetFocus(self->rows_.back().button); return 0;
        case VK_RETURN: self->activate(i); return 0;
        }
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(button, buttonProcedure, id);
    return DefSubclassProc(button, message, w, l);
}

LRESULT TabList::message(UINT message, WPARAM w, LPARAM l) {
    switch (message) {
    case WM_SIZE: {
        RECT client{};
        GetClientRect(window_, &client);
        if (client.right != width_) layout(scroll_);
        else scrollTo(scroll_);
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(window_, &client);
        const auto dc = reinterpret_cast<HDC>(w);
        SetDCBrushColor(dc, palette(appearance_).canvas.value());
        FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        return 1;
    }
    case WM_DRAWITEM: draw(*reinterpret_cast<const DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_NOTIFY: {
        auto* tip = reinterpret_cast<NMTTDISPINFOW*>(l);
        if (tip->hdr.hwndFrom == tooltip_ && tip->hdr.code == TTN_GETDISPINFOW) {
            const int i = index(reinterpret_cast<HWND>(tip->hdr.idFrom));
            if (i >= 0 && static_cast<std::size_t>(i) < tabs_.size()) tip->lpszText = tabs_[i].title.data();
        }
        return 0;
    }
    case WM_COMMAND: {
        const int i = index(reinterpret_cast<HWND>(l));
        if (i < 0) break;
        if (HIWORD(w) == BN_CLICKED) activate(i);
        if (HIWORD(w) == BN_SETFOCUS) reveal(rows_[i]);
        return 0;
    }
    case WM_CONTEXTMENU: {
        const int i = index(reinterpret_cast<HWND>(w));
        if (i < 0 || static_cast<std::size_t>(i) >= tabs_.size()) break;
        if (l == -1) {
            POINT point{padX_, std::clamp(rows_[i].top + rows_[i].height - scroll_, 0, viewHeight())};
            ClientToScreen(window_, &point);
            l = MAKELPARAM(point.x, point.y);
        }
        PostMessageW(GetParent(window_), tabMenuMessage, tabs_[i].key, l);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        UINT lines{};
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        wheelRemainder_ += GET_WHEEL_DELTA_WPARAM(w);
        const int step = lines == WHEEL_PAGESCROLL ? viewHeight() : static_cast<int>(lines) * lineStep_;
        const int change = wheelRemainder_ / WHEEL_DELTA;
        wheelRemainder_ %= WHEEL_DELTA;
        if (change) scrollTo(scroll_ - change * step);
        return 0;
    }
    case WM_VSCROLL: {
        int position = scroll_;
        switch (LOWORD(w)) {
        case SB_LINEUP: position -= lineStep_; break;
        case SB_LINEDOWN: position += lineStep_; break;
        case SB_PAGEUP: position -= viewHeight(); break;
        case SB_PAGEDOWN: position += viewHeight(); break;
        case SB_TOP: position = 0; break;
        case SB_BOTTOM: position = totalHeight_; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: {
            SCROLLINFO info{sizeof(info), SIF_TRACKPOS};
            if (GetScrollInfo(window_, SB_VERT, &info)) position = info.nTrackPos;
            break;
        }
        }
        if (position != scroll_) scrollTo(position);
        return 0;
    }
    }
    return DefWindowProcW(window_, message, w, l);
}

} // namespace sidebar
