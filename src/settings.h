#pragma once

#include "model.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace sidebar {

struct Settings {
    std::wstring editor;
    int width = 200;
    std::optional<Rect> normal;
    std::wstring monitor;
};

std::filesystem::path configDirectory(bool portable);
Settings loadSettings(const std::filesystem::path& directory);
bool saveSettings(const std::filesystem::path& directory, const Settings& settings);
std::wstring editorPath(const std::wstring& input);

class Diagnostics {
public:
    bool open(const std::filesystem::path& directory);
    void write(std::string_view event, std::uint64_t generation = 0, std::uint64_t transaction = 0,
               std::optional<Rect> target = {}, std::uint64_t elapsed = 0);

private:
    std::filesystem::path path_;
    std::ofstream log_;
};

} // namespace sidebar
