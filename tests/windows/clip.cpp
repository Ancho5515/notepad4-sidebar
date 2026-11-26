#include "clip.h"

#include <dwmapi.h>

using namespace sidebar;

TestClip::TestClip(const std::filesystem::path& file, Rect work, HWND backdrop, std::vector<DWORD> allowed)
    : region_{work.left + 4, work.top + 4, work.right - 4, work.bottom - 4},
      backdrop_(backdrop), allowed_(std::move(allowed)) {
    constexpr LONG width = 768;
    const auto height = MulDiv(width, region_.height(), region_.width());
    auto& info = bitmapInfo_.bmiHeader;
    info.biSize = sizeof(info);
    info.biWidth = width;
    info.biHeight = height;
    info.biPlanes = 1;
    info.biBitCount = 32;
    info.biCompression = BI_RGB;
    info.biSizeImage = static_cast<DWORD>(width * height * 4);
    AVIFileInit();
    if (!safeToCapture()) return;
    screen_ = GetDC(nullptr);
    if (!screen_) return;
    canvas_ = CreateCompatibleDC(screen_);
    if (!canvas_) return;
    bitmap_ = CreateDIBSection(screen_, &bitmapInfo_, DIB_RGB_COLORS, &data_, nullptr, 0);
    if (!bitmap_) return;
    previous_ = SelectObject(canvas_, bitmap_);
    SetStretchBltMode(canvas_, HALFTONE);
    if (FAILED(AVIFileOpenW(&file_, file.c_str(), OF_WRITE | OF_CREATE, nullptr))) return;
    AVISTREAMINFOW format{};
    format.fccType = streamtypeVIDEO;
    format.dwScale = 1;
    format.dwRate = 20;
    format.dwSuggestedBufferSize = info.biSizeImage;
    format.rcFrame = {0, 0, width, height};
    ready_ = SUCCEEDED(AVIFileCreateStreamW(file_, &stream_, &format)) &&
             SUCCEEDED(AVIStreamSetFormat(stream_, 0, &info, sizeof(info)));
}

TestClip::~TestClip() {
    if (stream_) AVIStreamRelease(stream_);
    if (file_) AVIFileRelease(file_);
    AVIFileExit();
    if (previous_) SelectObject(canvas_, previous_);
    if (bitmap_) DeleteObject(bitmap_);
    if (canvas_) DeleteDC(canvas_);
    if (screen_) ReleaseDC(nullptr, screen_);
}

bool TestClip::safeToCapture() const {
    DWORD foreground{};
    GetWindowThreadProcessId(GetForegroundWindow(), &foreground);
    if (std::ranges::find(allowed_, foreground) == allowed_.end()) return false;
    RECT shield{};
    if (!IsWindowVisible(backdrop_) || IsIconic(backdrop_) ||
        FAILED(DwmGetWindowAttribute(backdrop_, DWMWA_EXTENDED_FRAME_BOUNDS, &shield, sizeof(shield))) ||
        shield.left > region_.left || shield.top > region_.top || shield.right < region_.right || shield.bottom < region_.bottom)
        return false;

    // The fixture covers the capture region. Abort if another app overlays it.
    const RECT region = toWin(region_);
    auto window = GetWindow(backdrop_, GW_HWNDPREV);
    for (unsigned i = 0; window && i < 512; ++i, window = GetWindow(window, GW_HWNDPREV)) {
        if (!IsWindowVisible(window) || IsIconic(window)) continue;
        DWORD pid{};
        GetWindowThreadProcessId(window, &pid);
        if (std::ranges::find(allowed_, pid) != allowed_.end()) continue;
        DWORD cloaked{};
        if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) continue;
        RECT bounds{}, area{};
        if (GetWindowRect(window, &bounds) && IntersectRect(&area, &bounds, &region)) return false;
    }
    return !window;
}

bool TestClip::sample(unsigned milliseconds) {
    if (!ready_) return false;
    const auto end = GetTickCount64() + milliseconds;
    const auto initial = frames_;
    while (GetTickCount64() < end) {
        if (safeToCapture()) {
            const auto& info = bitmapInfo_.bmiHeader;
            if (!StretchBlt(canvas_, 0, 0, info.biWidth, info.biHeight, screen_, region_.left, region_.top,
                            region_.width(), region_.height(), SRCCOPY) ||
                FAILED(AVIStreamWrite(stream_, frames_, 1, data_, static_cast<LONG>(info.biSizeImage),
                                      AVIIF_KEYFRAME, nullptr, nullptr))) return false;
            ++frames_;
        }
        Sleep(45);
    }
    return frames_ > initial;
}
