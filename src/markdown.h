#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace sidebar {

inline constexpr std::size_t markdownByteLimit = 256 * 1024;

// Return a stable document label, excluding the edit/read-only indicators.
std::wstring_view markdownDocument(std::wstring_view caption);
std::string renderMarkdown(std::wstring_view text, int widthDip);

} // namespace sidebar
