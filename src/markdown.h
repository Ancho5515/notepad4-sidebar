#pragma once

#include "theme.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace sidebar {

inline constexpr std::size_t markdownByteLimit = 256 * 1024;

// Return a stable document label, excluding the edit/read-only indicators.
std::wstring_view markdownDocument(std::wstring_view caption);

inline constexpr std::wstring_view markdownLinkPrefix = L"https://preview.invalid/notepad4/";
struct RenderedMarkdown {
    std::string rtf;
    std::vector<std::wstring> links;
    std::vector<std::wstring> headings;
};
RenderedMarkdown renderMarkdown(std::wstring_view text, int widthDip, Appearance appearance);

} // namespace sidebar
