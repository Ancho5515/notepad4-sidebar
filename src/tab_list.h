#pragma once

#include "tab_labels.h"
#include "theme.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

namespace sidebar {

inline constexpr UINT tabActivateMessage = WM_APP + 9, tabMenuMessage = WM_APP + 10;

class TabList {
public:
    HWND create(HWND parent, UINT id);
    HWND window() const { return window_; }
    void setFont(const LOGFONTW& font, UINT dpi);
    void setAppearance(Appearance appearance);
    void update(std::vector<Tab> tabs, std::uint64_t active);

private:
    struct Row {
        HWND button{};
        TabLabel label;
        Microsoft::WRL::ComPtr<IDWriteTextLayout> name, directory;
        int top{}, height{}, nameHeight{};
    };

    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK buttonProcedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT message(UINT message, WPARAM w, LPARAM l);
    int index(HWND button) const;
    void activate(int index) const;
    void layout(int scroll);
    int viewHeight() const;
    void scrollTo(int position);
    void reveal(const Row& row);
    void draw(const DRAWITEMSTRUCT& item);
    bool prepareTarget();

    HWND window_{}, tooltip_{};
    std::vector<Tab> tabs_;
    std::vector<Row> rows_;
    std::uint64_t active_{};
    Appearance appearance_ = Appearance::Light;
    int scroll_{}, totalHeight_{}, width_{}, wheelRemainder_{};
    int padX_{}, padY_{}, gap_{}, lineStep_{};
    Microsoft::WRL::ComPtr<IDWriteFactory> writer_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> format_;
    Microsoft::WRL::ComPtr<ID2D1Factory> painter_;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> target_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> text_, directory_, difference_;
};

} // namespace sidebar
