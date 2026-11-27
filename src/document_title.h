#pragma once

#include <initializer_list>
#include <string_view>

namespace sidebar {

inline bool drivePath(std::wstring_view path) {
    return path.size() >= 3 && ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) &&
           path[1] == L':' && (path[2] == L'/' || path[2] == L'\\');
}

struct DocumentPath {
    std::wstring_view filename, directory;
};

inline DocumentPath splitDocumentPath(std::wstring_view document) {
    if (document.ends_with(L']')) {
        for (auto split = document.find(L" ["); split != document.npos; split = document.find(L" [", split + 2)) {
            const auto directory = document.substr(split + 2, document.size() - split - 3);
            if (drivePath(directory) || directory.starts_with(L"\\\\")) return {document.substr(0, split), directory};
        }
    }
    if (drivePath(document) || document.starts_with(L"\\\\")) {
        const auto split = document.find_last_of(L"/\\");
        return {document.substr(split + 1), document.substr(0, split == 2 ? 3 : split)};
    }
    return {document, {}};
}

struct DocumentTitle {
    std::wstring_view document, dirty, readOnly;
};

inline DocumentTitle splitDocumentTitle(std::wstring_view caption) {
    constexpr std::wstring_view app = L" - Notepad4";
    if (!caption.ends_with(app)) return {};
    caption.remove_suffix(app.size());
    DocumentTitle title;
    if (caption.starts_with(L"* ")) {
        title.dirty = caption.substr(0, 2);
        caption.remove_prefix(2);
    }
    for (const std::wstring_view suffix : {L" (只读文件)", L" (只读模式)", L" (Read Only File)", L" (Read Only Mode)"}) {
        if (caption.ends_with(suffix)) {
            title.readOnly = suffix;
            caption.remove_suffix(suffix.size());
            break;
        }
    }
    title.document = caption;
    return title;
}

} // namespace sidebar
