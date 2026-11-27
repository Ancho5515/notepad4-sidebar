#include "desktop_checks.h"

#include <ole2.h>
#include <exdisp.h>
#include <shldisp.h>
#include <wrl/client.h>

#include <cmath>
#include <fstream>

using sidebar::Rect;

namespace {

COLORREF bitmapColor(COLORREF color) { return RGB(GetBValue(color), GetGValue(color), GetRValue(color)); }

BITMAPINFOHEADER bitmapHeader(Rect rect) {
    BITMAPINFOHEADER header{};
    header.biSize = sizeof(header);
    header.biWidth = rect.width();
    header.biHeight = -rect.height();
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    return header;
}

} // namespace

ScreenPixels capture(Rect rect) {
    if (rect.width() <= 0 || rect.height() <= 0) return {};
    const HWND desktop = nullptr;
    const HDC display = GetDC(desktop);
    if (!display) return {};
    const HDC buffer = CreateCompatibleDC(display);
    BITMAPINFO format{};
    format.bmiHeader = bitmapHeader(rect);
    void* bits{};
    const HBITMAP bitmap = CreateDIBSection(display, &format, DIB_RGB_COLORS, &bits, nullptr, 0);
    const HGDIOBJ old = buffer && bitmap ? SelectObject(buffer, bitmap) : nullptr;
    ScreenPixels pixels;
    if (old && BitBlt(buffer, 0, 0, rect.width(), rect.height(), display, rect.left, rect.top, SRCCOPY)) {
        GdiFlush();
        pixels.area = rect;
        const auto* begin = static_cast<const COLORREF*>(bits);
        pixels.bgr.assign(begin, begin + static_cast<std::size_t>(rect.width()) * rect.height());
    }
    if (old) SelectObject(buffer, old);
    if (bitmap) DeleteObject(bitmap);
    if (buffer) DeleteDC(buffer);
    ReleaseDC(desktop, display);
    return pixels;
}

int ScreenPixels::count(Rect zone, COLORREF color) const {
    int matches = 0;
    const auto expected = bitmapColor(color);
    for (int y = std::max(zone.top, area.top); y < std::min(zone.bottom, area.bottom); ++y) {
        for (int x = std::max(zone.left, area.left); x < std::min(zone.right, area.right); ++x) {
            const auto offset = static_cast<std::size_t>(y - area.top) * area.width() + x - area.left;
            if ((bgr[offset] & 0xffffff) == expected) ++matches;
        }
    }
    return matches;
}

std::vector<POINT> ScreenPixels::textLines(COLORREF color) const {
    std::vector<POINT> result;
    const auto expected = bitmapColor(color);
    int previous = area.top - 20;
    for (int y = area.top; y < area.bottom; ++y) {
        int count = 0, first = 0;
        for (int x = area.left; x < area.right; ++x) {
            const auto offset = static_cast<std::size_t>(y - area.top) * area.width() + x - area.left;
            if ((bgr[offset] & 0xffffff) != expected) continue;
            if (++count == 3) first = x;
        }
        if (count < 3) continue;
        if (y - previous > 6) result.push_back({first, y});
        previous = y;
    }
    return result;
}

bool ScreenPixels::save(const std::filesystem::path& file) const {
    if (bgr.empty()) return false;
    const auto image = bitmapHeader(area);
    BITMAPFILEHEADER header{};
    header.bfType = 0x4d42;
    header.bfOffBits = sizeof(header) + sizeof(image);
    header.bfSize = header.bfOffBits + static_cast<DWORD>(bgr.size() * sizeof(COLORREF));
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.write(reinterpret_cast<const char*>(&image), sizeof(image));
    out.write(reinterpret_cast<const char*>(bgr.data()), static_cast<std::streamsize>(header.bfSize - header.bfOffBits));
    return static_cast<bool>(out);
}

double contrast(COLORREF a, COLORREF b) {
    const auto linear = [](BYTE component) {
        const auto s = component / 255.0;
        return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
    };
    const auto luminance = [&](COLORREF color) {
        return 0.2126 * linear(GetRValue(color)) + 0.7152 * linear(GetGValue(color)) + 0.0722 * linear(GetBValue(color));
    };
    const auto x = luminance(a), y = luminance(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}

HWND explorerSelected(const std::filesystem::path& file) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IShellWindows> shells;
    LONG count{};
    if (FAILED(CoCreateInstance(__uuidof(ShellWindows), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&shells))) ||
        FAILED(shells->get_Count(&count))) return nullptr;
    for (LONG i = 0; i < count; ++i) {
        VARIANT index{};
        index.vt = VT_I4;
        index.lVal = i;
        ComPtr<IDispatch> entry, document;
        ComPtr<IWebBrowserApp> browser;
        ComPtr<IShellFolderViewDual> view;
        ComPtr<FolderItems> selection;
        SHANDLE_PTR hwnd{};
        if (FAILED(shells->Item(index, entry.GetAddressOf())) || !entry || FAILED(entry.As(&browser)) ||
            FAILED(browser->get_HWND(&hwnd)) || FAILED(browser->get_Document(document.GetAddressOf())) || !document ||
            FAILED(document.As(&view)) || FAILED(view->SelectedItems(selection.GetAddressOf())) || !selection) continue;
        LONG selected{};
        if (FAILED(selection->get_Count(&selected)) || selected != 1) continue;
        index.lVal = 0;
        ComPtr<FolderItem> item;
        BSTR path{};
        if (FAILED(selection->Item(index, item.GetAddressOf())) || !item || FAILED(item->get_Path(&path))) continue;
        const bool matches = path && sidebar::samePath(file.native(), path);
        SysFreeString(path);
        if (matches) return reinterpret_cast<HWND>(hwnd);
    }
    return nullptr;
}

LoopbackPage::~LoopbackPage() {
    if (client_ != INVALID_SOCKET) closesocket(client_);
    if (listener_ != INVALID_SOCKET) closesocket(listener_);
    if (initialized_) WSACleanup();
}

bool LoopbackPage::listen() {
    WSADATA winsock{};
    initialized_ = WSAStartup(MAKEWORD(2, 2), &winsock) == 0;
    if (!initialized_) return false;
    listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener_ == INVALID_SOCKET) return false;
    SOCKADDR_IN local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(local);
    u_long nonblocking = 1;
    if (bind(listener_, reinterpret_cast<const SOCKADDR*>(&local), size) || ::listen(listener_, SOMAXCONN) ||
        getsockname(listener_, reinterpret_cast<SOCKADDR*>(&local), &size) || ioctlsocket(listener_, FIONBIO, &nonblocking)) return false;
    port_ = ntohs(local.sin_port);
    return port_ != 0;
}

std::string LoopbackPage::url() const {
    return "http://127.0.0.1:" + std::to_string(port_) + "/sidebar-fixture";
}

bool LoopbackPage::requested() {
    if (client_ == INVALID_SOCKET) client_ = accept(listener_, nullptr, nullptr);
    if (client_ == INVALID_SOCKET) return false;
    char bytes[2048];
    const int received = recv(client_, bytes, sizeof(bytes), 0);
    if (received == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) return false;
    if (received > 0) {
        request_.append(bytes, received);
        if (request_.find("\r\n\r\n") == request_.npos && request_.size() <= 8192) return false;
    }
    const bool route = request_.starts_with("GET /sidebar-fixture HTTP/");
    if (route) {
        constexpr std::string_view page = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: text/html; charset=utf-8\r\n\r\n"
                                          "<!doctype html><title>Notepad4 Sidebar Link Fixture</title>Preview link passed.";
        send(client_, page.data(), static_cast<int>(page.size()), 0);
    }
    closesocket(client_);
    client_ = INVALID_SOCKET;
    request_.clear();
    return route;
}
