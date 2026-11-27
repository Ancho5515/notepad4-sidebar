#pragma once

#include <cstdint>

namespace sidebar {

enum class Appearance { Light, Dark };

struct Color {
    std::uint8_t red, green, blue;

    constexpr std::uint32_t value() const {
        return red | (static_cast<std::uint32_t>(green) << 8) | (static_cast<std::uint32_t>(blue) << 16);
    }
};

struct Palette {
    Color surface, canvas, text, link, secondary, code, selection, disabled, border;
};

constexpr Palette palette(Appearance appearance) {
    if (appearance == Appearance::Dark) {
        return {{32, 36, 44}, {24, 27, 33}, {235, 239, 248}, {133, 201, 255}, {183, 196, 216},
                {52, 60, 74}, {45, 67, 99}, {156, 169, 188}, {109, 123, 145}};
    }
    return {{244, 246, 249}, {255, 255, 255}, {28, 35, 46}, {0, 91, 163}, {77, 89, 107},
            {233, 239, 248}, {218, 231, 248}, {82, 90, 103}, {112, 124, 141}};
}

constexpr Appearance editorAppearance(std::uint32_t background) {
    const auto luma = (background & 255) * 299 + ((background >> 8) & 255) * 587 + ((background >> 16) & 255) * 114;
    return luma < 128000 ? Appearance::Dark : Appearance::Light;
}

} // namespace sidebar
