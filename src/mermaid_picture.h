#pragma once

#include "theme.h"

#include <string>
#include <string_view>

namespace sidebar {

std::string mermaidPicture(std::wstring_view source, int widthDip, Appearance appearance);

} // namespace sidebar
