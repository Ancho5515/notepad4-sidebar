#include "startup.h"

#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <iostream>
#include <optional>

namespace {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using namespace sidebar;

bool check(bool result, const char* scenario) {
    std::cout << (result ? "PASS " : "FAIL ") << scenario << '\n';
    return result;
}

std::optional<std::wstring> shortcutArguments(const fs::path& file) {
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> persistence;
    wchar_t args[MAX_PATH]{};
    if (FAILED(CoCreateInstance(__uuidof(ShellLink), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&persistence)) || FAILED(persistence->Load(file.c_str(), STGM_READ)) ||
        FAILED(link->GetArguments(args, ARRAYSIZE(args)))) return {};
    return std::wstring(args);
}

bool runCases(const fs::path& shortcut, const fs::path& executable, const fs::path& other) {
    bool ok = check(!loginStartupEnabled(shortcut, executable) &&
                    setLoginStartup(shortcut, executable, false, false) && !fs::exists(shortcut),
                    "absent shortcut is disabled and removing it is idempotent");
    ok &= check(setLoginStartup(shortcut, executable, false, true) && loginStartupEnabled(shortcut, executable) &&
                shortcutArguments(shortcut) == L"" && setLoginStartup(shortcut, executable, false, true),
                "normal startup creates a shortcut without portable arguments and can be enabled again");
    ok &= check(!loginStartupEnabled(shortcut, other) && !setLoginStartup(shortcut, other, true, true) &&
                !setLoginStartup(shortcut, other, false, false) && loginStartupEnabled(shortcut, executable) &&
                shortcutArguments(shortcut) == L"", "a shortcut to a different program is preserved");
    ok &= check(setLoginStartup(shortcut, executable, false, false) && !loginStartupEnabled(shortcut, executable) &&
                !fs::exists(shortcut), "disabling removes the shortcut to this executable");
    ok &= check(setLoginStartup(shortcut, executable, true, true) && loginStartupEnabled(shortcut, executable) &&
                shortcutArguments(shortcut) == L"--portable", "portable startup preserves --portable");
    return ok;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 1 || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 2;
    GUID guid{};
    wchar_t name[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, name, ARRAYSIZE(name))) {
        CoUninitialize();
        return 2;
    }
    const auto directory = fs::temp_directory_path() / (std::wstring(L"Notepad4Sidebar-") + name);
    const auto shortcut = directory / L"Notepad4 Sidebar.lnk";
    const auto executable = directory / L"Notepad4 Sidebar 便携.exe";
    const auto other = fs::absolute(argv[0]).make_preferred();
    std::error_code error;
    const bool created = fs::create_directory(directory, error);
    const bool ok = created && fs::copy_file(other, executable, error) && runCases(shortcut, executable, other);
    if (created) {
        fs::remove(shortcut, error);
        fs::remove(executable, error);
        fs::remove(directory, error);
    }
    CoUninitialize();
    return ok ? 0 : 1;
}
