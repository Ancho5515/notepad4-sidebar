#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace sidebar {

struct Tab {
    std::uint64_t key{};
    std::wstring title, label;
    bool operator==(const Tab&) const = default;
};

struct TextSpan { std::size_t start, length; };

struct TabLabel {
    std::wstring name, directory;
    std::vector<TextSpan> differences;
};

std::vector<TabLabel> tabLabels(std::span<const Tab> tabs);

} // namespace sidebar
