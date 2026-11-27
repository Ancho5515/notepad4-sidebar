#pragma once

#include <filesystem>

namespace sidebar {

std::filesystem::path loginShortcutPath();
// The calling thread must have initialized COM.
bool loginStartupEnabled(const std::filesystem::path& shortcut, const std::filesystem::path& executable);
bool setLoginStartup(const std::filesystem::path& shortcut, const std::filesystem::path& executable,
                     bool portable, bool enable);

} // namespace sidebar
