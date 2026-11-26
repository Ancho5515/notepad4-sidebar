#pragma once

#include "win32_backend.h"

#include <filesystem>
#include <vfw.h>

class TestClip {
public:
    TestClip(const std::filesystem::path& file, sidebar::Rect screen, HWND backdrop, std::vector<DWORD> allowed);
    ~TestClip();
    TestClip(const TestClip&) = delete;
    TestClip& operator=(const TestClip&) = delete;
    bool sample(unsigned milliseconds);

private:
    bool safeToCapture() const;
    sidebar::Rect region_;
    HWND backdrop_;
    std::vector<DWORD> allowed_;
    HDC screen_{}, canvas_{};
    HBITMAP bitmap_{};
    HGDIOBJ previous_{};
    PAVIFILE file_{};
    PAVISTREAM stream_{};
    BITMAPINFO bitmapInfo_{};
    void* data_{};
    LONG frames_ = 0;
    bool ready_ = false;
};
