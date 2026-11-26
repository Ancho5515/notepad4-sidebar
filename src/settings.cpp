#include "settings.h"
#include "win32_backend.h"

#include <shlobj.h>
#include <sstream>

namespace sidebar {
namespace fs = std::filesystem;

fs::path configDirectory(bool portable) {
    if (portable) {
        std::wstring exe(32768, L'\0');
        const auto size = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
        if (!size || size >= exe.size()) return {};
        exe.resize(size);
        return fs::path(exe).parent_path() / L"config";
    }
    PWSTR raw{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &raw))) return {};
    const auto path = fs::path(raw) / L"Notepad4Sidebar";
    CoTaskMemFree(raw);
    return path;
}

std::wstring editorPath(const std::wstring& input) {
    if (input.empty()) return {};
    std::error_code error;
    const fs::path full = fs::absolute(fs::path(input), error).lexically_normal().make_preferred();
    if (error || !fs::is_regular_file(full, error) || !samePath(full.extension().native(), L".exe")) return {};
    return full.native();
}

Settings loadSettings(const fs::path& directory) {
    Settings settings;
    if (directory.empty()) return settings;
    const auto file = directory / L"settings.ini";
    const auto read = [&](const wchar_t* key) {
        std::wstring value(32768, L'\0');
        const auto length = GetPrivateProfileStringW(L"Sidebar", key, L"", value.data(),
                                                     static_cast<DWORD>(value.size()), file.c_str());
        value.resize(length);
        return value;
    };
    settings.editor = read(L"Editor");
    settings.monitor = read(L"Monitor");
    std::wistringstream width(read(L"Width"));
    int value{};
    if (width >> value && (width >> std::ws).eof() && value >= 140 && value <= 360) settings.width = value;
    std::wistringstream position(read(L"Normal"));
    Rect rect;
    if (position >> rect.left >> rect.top >> rect.right >> rect.bottom && (position >> std::ws).eof() &&
        rect.left >= -100000 && rect.top >= -100000 && rect.right <= 100000 && rect.bottom <= 100000 &&
        rect.right > rect.left && rect.bottom > rect.top) settings.normal = rect;
    return settings;
}

bool saveSettings(const fs::path& directory, const Settings& settings) {
    if (directory.empty()) return false;
    std::error_code error;
    fs::create_directories(directory, error);
    if (error) return false;
    const auto file = directory / L"settings.ini";
    const auto temp = directory / L"settings.ini.tmp";
    std::wstring data = L"\ufeff[Sidebar]\r\nEditor=" + settings.editor + L"\r\nWidth=" +
                        std::to_wstring(settings.width) + L"\r\nMonitor=" + settings.monitor + L"\r\n";
    if (settings.normal) {
        const auto r = *settings.normal;
        data += L"Normal=" + std::to_wstring(r.left) + L" " + std::to_wstring(r.top) + L" " +
                std::to_wstring(r.right) + L" " + std::to_wstring(r.bottom) + L"\r\n";
    }
    std::ofstream output(temp, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size() * sizeof(wchar_t)));
    output.close();
    return output && MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

bool Diagnostics::open(const fs::path& directory) {
    if (directory.empty()) return false;
    std::error_code error;
    fs::create_directories(directory, error);
    if (error) return false;
    path_ = directory / L"diagnostics.log";
    log_.open(path_, std::ios::trunc);
    return static_cast<bool>(log_);
}

void Diagnostics::write(std::string_view event, std::uint64_t generation, std::uint64_t transaction,
                        std::optional<Rect> target, std::uint64_t elapsed) {
    if (!log_.is_open() || !log_) return;
    if (log_.tellp() > 512 * 1024) {
        log_.close();
        log_.open(path_, std::ios::trunc);
    }
    log_ << GetTickCount64() << ' ' << event << " member=" << generation << " txn=" << transaction;
    if (target) log_ << " frame=" << target->left << ',' << target->top << ',' << target->right << ',' << target->bottom;
    if (elapsed) log_ << " elapsed_ms=" << elapsed;
    log_ << std::endl;
}

} // namespace sidebar
