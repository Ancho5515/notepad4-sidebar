#include "tab_labels.h"
#include "document_title.h"

#include <windows.h>

#include <algorithm>

namespace sidebar {
namespace {

bool equal(std::wstring_view lhs, std::wstring_view rhs) {
    return CompareStringOrdinal(lhs.data(), static_cast<int>(lhs.size()), rhs.data(), static_cast<int>(rhs.size()), TRUE) == CSTR_EQUAL;
}

std::vector<TextSpan> components(std::wstring_view directory) {
    constexpr std::wstring_view separators = L"/\\";
    std::vector<TextSpan> parts;
    for (auto start = directory.find_first_not_of(separators); start != directory.npos;) {
        const auto end = directory.find_first_of(separators, start);
        parts.push_back({start, std::min(end, directory.size()) - start});
        start = end == directory.npos ? directory.npos : directory.find_first_not_of(separators, end);
    }
    return parts;
}

void markDifferences(std::wstring_view directory, std::span<const TextSpan> parts,
                     std::wstring_view peerDirectory, std::span<const TextSpan> peer, std::vector<bool>& different) {
    const auto match = [&](std::size_t left, std::size_t right) {
        return equal(directory.substr(parts[left].start, parts[left].length),
                     peerDirectory.substr(peer[right].start, peer[right].length));
    };
    std::size_t first = 0, end = parts.size(), peerEnd = peer.size();
    while (first < end && first < peerEnd && match(first, first)) ++first;
    while (first < end && first < peerEnd && match(end - 1, peerEnd - 1)) { --end; --peerEnd; }
    for (auto i = first; i < end; ++i) {
        if (i >= peerEnd || !match(i, i)) different[i] = true;
    }
}

} // namespace

std::vector<TabLabel> tabLabels(std::span<const Tab> tabs) {
    struct PathParts { std::wstring_view file; std::vector<TextSpan> folders; };
    std::vector<TabLabel> labels;
    std::vector<PathParts> paths;
    labels.reserve(tabs.size());
    paths.reserve(tabs.size());
    for (const auto& tab : tabs) {
        const auto title = splitDocumentTitle(tab.title);
        const auto path = splitDocumentPath(title.document);
        auto& label = labels.emplace_back();
        paths.push_back({path.filename, components(path.directory)});
        if (path.filename.empty()) {
            label.name = tab.label.empty() ? tab.title : tab.label;
            continue;
        }
        label.name = title.dirty;
        label.name += path.filename;
        label.name += title.readOnly;
        if (tab.label.size() > tab.title.size() && tab.label.starts_with(tab.title)) label.name += tab.label.substr(tab.title.size());
        label.directory = path.directory;
    }
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const auto& path = paths[i];
        if (path.folders.empty()) continue;
        std::vector<bool> different(path.folders.size());
        for (std::size_t j = 0; j < labels.size(); ++j) {
            if (i == j || paths[j].folders.empty() || !equal(path.file, paths[j].file) ||
                equal(labels[i].directory, labels[j].directory)) continue;
            markDifferences(labels[i].directory, path.folders, labels[j].directory, paths[j].folders, different);
        }
        for (std::size_t n = 0; n < path.folders.size(); ++n) {
            if (different[n]) labels[i].differences.push_back(path.folders[n]);
        }
    }
    return labels;
}

} // namespace sidebar
