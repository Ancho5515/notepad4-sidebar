#include "link_target.h"

#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>

#include <algorithm>
#include <filesystem>

namespace sidebar {
namespace {
namespace fs = std::filesystem;

bool startsWith(std::wstring_view text, std::wstring_view prefix) {
    return text.size() >= prefix.size() &&
           CompareStringOrdinal(text.data(), static_cast<int>(prefix.size()), prefix.data(),
                                static_cast<int>(prefix.size()), TRUE) == CSTR_EQUAL;
}

bool validWebUrl(std::wstring_view text) {
    const std::size_t schemeLength = startsWith(text, L"https://") ? 8 : startsWith(text, L"http://") ? 7 : 0;
    if (!schemeLength || std::ranges::any_of(text, [](wchar_t c) {
        return c <= L' ' || c == 127 || c == L'"' || c == L'\\' || c == L'<' || c == L'>';
    })) return false;
    const auto rest = text.substr(schemeLength);
    const auto host = rest.substr(0, rest.find_first_of(L"/?#"));
    return !host.empty() && !host.starts_with(L':') && host.find(L'@') == host.npos;
}

bool shellOpen(const wchar_t* target, const wchar_t* verb) {
    SHELLEXECUTEINFOW invocation{};
    invocation.cbSize = sizeof(invocation);
    invocation.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    invocation.lpVerb = verb;
    invocation.lpFile = target;
    invocation.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&invocation) != FALSE;
}

bool drivePath(std::wstring_view path) {
    return path.size() >= 3 && ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) &&
           path[1] == L':' && (path[2] == L'/' || path[2] == L'\\');
}

int hex(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}

std::optional<std::wstring> decodePath(std::wstring_view text) {
    std::wstring path;
    path.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        if (text[i] != L'%') {
            path += text[i++];
            continue;
        }
        std::string bytes;
        while (i < text.size() && text[i] == L'%') {
            if (text.size() - i < 3) return std::nullopt;
            const auto high = hex(text[i + 1]), low = hex(text[i + 2]);
            if (high < 0 || low < 0) return std::nullopt;
            bytes += static_cast<char>(16 * high + low);
            i += 3;
        }
        const auto count = static_cast<int>(bytes.size());
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), count, nullptr, 0);
        if (!length) return std::nullopt;
        const auto offset = path.size();
        path.resize(offset + length);
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), count, path.data() + offset, length);
    }
    return path;
}

std::wstring_view documentDirectory(std::wstring_view title) {
    if (title.ends_with(L']')) {
        for (auto i = title.find(L" ["); i != title.npos; i = title.find(L" [", i + 2)) {
            const auto directory = title.substr(i + 2, title.size() - i - 3);
            if (drivePath(directory)) return directory;
        }
    }
    if (drivePath(title)) {
        const auto slash = title.find_last_of(L"/\\");
        return title.substr(0, slash + 1);
    }
    return {};
}

bool validComponent(std::wstring_view component) {
    if (component.empty() || component == L"." || component == L"..") return true;
    if (component.ends_with(L'.') || component.ends_with(L' ') || std::ranges::any_of(component, [](wchar_t c) {
        return c < L' ' || c == 127 || std::wstring_view(L"<>:\"|?*").find(c) != std::wstring_view::npos;
    })) return false;
    auto name = component.substr(0, component.find(L'.'));
    while (name.ends_with(L' ')) name.remove_suffix(1);
    for (const std::wstring_view device : {L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$"}) {
        if (name.size() == device.size() && startsWith(name, device)) return false;
    }
    return name.size() != 4 || (!startsWith(name, L"COM") && !startsWith(name, L"LPT")) ||
           std::wstring_view(L"123456789¹²³").find(name.back()) == std::wstring_view::npos;
}

bool validPath(std::wstring_view path) {
    if (drivePath(path)) path.remove_prefix(3);
    else if (path.starts_with(L'/') || path.starts_with(L'\\')) return false;
    for (;;) {
        const auto split = path.find_first_of(L"/\\");
        if (!validComponent(path.substr(0, split))) return false;
        if (split == path.npos) return true;
        path.remove_prefix(split + 1);
    }
}
} // namespace

std::optional<LinkTarget> resolveLink(std::wstring_view href, std::wstring_view document) {
    if (href.empty() || href.size() >= 32768 || href.find(L'\0') != href.npos) return std::nullopt;
    if (validWebUrl(href)) return LinkTarget{LinkKind::Web, std::wstring(href)};
    href = href.substr(0, href.find_first_of(L"?#"));
    const bool fileUrl = startsWith(href, L"file:");
    if (fileUrl) {
        if (startsWith(href, L"file:///")) href.remove_prefix(8);
        else if (startsWith(href, L"file://localhost/")) href.remove_prefix(17);
        else return std::nullopt;
    }
    const auto decoded = decodePath(href);
    if (!decoded || decoded->empty() || !validPath(*decoded)) return std::nullopt;
    fs::path path(*decoded);
    if (!drivePath(*decoded)) {
        if (fileUrl) return std::nullopt;
        const auto directory = documentDirectory(document);
        if (directory.empty() || !validPath(directory)) return std::nullopt;
        path = fs::path(directory) / path;
    }
    return LinkTarget{LinkKind::Local, path.lexically_normal().make_preferred().native()};
}

bool openLink(const LinkTarget& link) {
    if (link.kind == LinkKind::Web) return validWebUrl(link.value) && shellOpen(link.value.c_str(), L"open");
    if (!drivePath(link.value) || !validPath(link.value)) return false;
    const auto root = link.value.substr(0, 3);
    const UINT type = GetDriveTypeW(root.c_str());
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_CDROM && type != DRIVE_RAMDISK) return false;
    const auto attributes = GetFileAttributesW(link.value.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return false;
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) return shellOpen(link.value.c_str(), L"explore");
    const PIDLIST_ABSOLUTE item = ILCreateFromPathW(link.value.c_str());
    if (!item) return false;
    const auto opened = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
    ILFree(item);
    return SUCCEEDED(opened);
}

} // namespace sidebar
