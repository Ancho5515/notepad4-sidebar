#include "startup.h"

#include <windows.h>
#include <shlobj.h>
#include <wrl/client.h>

namespace sidebar {
namespace {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

struct Shortcut {
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;

    bool create() {
        return SUCCEEDED(CoCreateInstance(__uuidof(ShellLink), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) &&
               SUCCEEDED(link.As(&file));
    }
};
} // namespace

fs::path loginShortcutPath() {
    PWSTR folder{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Startup, 0, nullptr, &folder))) return {};
    auto result = fs::path(folder) / L"Notepad4 Sidebar.lnk";
    CoTaskMemFree(folder);
    return result;
}

bool loginStartupEnabled(const fs::path& shortcut, const fs::path& executable) {
    if (shortcut.empty() || executable.empty()) return false;
    Shortcut existing;
    wchar_t target[32768]{};
    return existing.create() && SUCCEEDED(existing.file->Load(shortcut.c_str(), STGM_READ)) &&
           existing.link->GetPath(target, static_cast<int>(std::size(target)), nullptr, SLGP_RAWPATH) == S_OK &&
           CompareStringOrdinal(target, -1, executable.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool setLoginStartup(const fs::path& shortcut, const fs::path& executable, bool portable, bool enable) {
    if (shortcut.empty() || !executable.is_absolute()) return false;
    const DWORD attributes = GetFileAttributesW(shortcut.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
            !loginStartupEnabled(shortcut, executable)) return false;
        if (!enable) return DeleteFileW(shortcut.c_str()) != FALSE;
    } else {
        const auto error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return false;
        if (!enable) return true;
    }
    Shortcut entry;
    return entry.create() && SUCCEEDED(entry.link->SetPath(executable.c_str())) &&
           SUCCEEDED(entry.link->SetArguments(portable ? L"--portable" : L"")) &&
           SUCCEEDED(entry.link->SetWorkingDirectory(executable.parent_path().c_str())) &&
           SUCCEEDED(entry.file->Save(shortcut.c_str(), TRUE));
}

} // namespace sidebar
