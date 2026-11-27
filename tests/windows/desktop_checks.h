#pragma once

#include <winsock2.h>

#include "win32_backend.h"

#include <filesystem>

struct ScreenPixels {
    sidebar::Rect area;
    std::vector<COLORREF> bgr;

    int count(sidebar::Rect zone, COLORREF color) const;
    std::vector<POINT> textLines(COLORREF color) const;
    bool save(const std::filesystem::path& file) const;
};

ScreenPixels capture(sidebar::Rect rect);
double contrast(COLORREF x, COLORREF y);
HWND explorerSelected(const std::filesystem::path& file);

class LoopbackPage {
public:
    ~LoopbackPage();
    bool listen();
    std::string url() const;
    bool requested();

private:
    SOCKET listener_ = INVALID_SOCKET, client_ = INVALID_SOCKET;
    unsigned short port_{};
    std::string request_;
    bool initialized_ = false;
};
