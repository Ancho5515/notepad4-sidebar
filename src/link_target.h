#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace sidebar {

enum class LinkKind { Web, Local };

struct LinkTarget {
    LinkKind kind;
    std::wstring value;
};

std::optional<LinkTarget> resolveLink(std::wstring_view href, std::wstring_view document);
std::optional<std::wstring> linkFragment(std::wstring_view href);
// Call on a background thread because Windows Shell operations may block.
bool openLink(const LinkTarget& link);

} // namespace sidebar
