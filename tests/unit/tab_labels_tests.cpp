#include "tab_labels.h"

#include <cstdlib>
#include <iostream>

using namespace sidebar;

void check(bool pass, const char* message) {
    if (pass) return;
    std::cerr << message << '\n';
    std::exit(1);
}

std::vector<std::wstring_view> differences(const TabLabel& label) {
    std::vector<std::wstring_view> parts;
    for (const auto span : label.differences) parts.push_back(std::wstring_view(label.directory).substr(span.start, span.length));
    return parts;
}

int main() {
    const auto labels = tabLabels(std::vector<Tab>{
        {1, L"* 说明 😃.md [D:\\项目 [旧版]\\甲方\\资料] - Notepad4", L""},
        {2, L"D:\\项目 [旧版]\\乙方\\资料\\说明 😃.MD (只读文件) - Notepad4", L""},
        {3, L"说明 😃.md [d:\\项目 [旧版]\\资料] - Notepad4", L""},
        {4, L"different.md [D:\\项目 [旧版]\\丙方\\资料] - Notepad4", L""},
        {5, L"C:\\root.md - Notepad4", L""},
        {6, L"说明 😃.md - Notepad4", L""},
        {7, L"未命名 - Notepad4", L"未命名 - Notepad4 [2]"},
        {8, L"source.md [\\\\server\\share\\work] - Notepad4", L""},
        {9, L"unexpected title", L"unexpected title"},
    });
    check(labels[0].name == L"* 说明 😃.md" && labels[0].directory == L"D:\\项目 [旧版]\\甲方\\资料",
          "name-first separates the parent path and preserves the dirty marker");
    check(labels[1].name == L"说明 😃.MD (只读文件)" && labels[1].directory == L"D:\\项目 [旧版]\\乙方\\资料",
          "full path splits at the basename and retains the read-only marker");
    check(differences(labels[0]) == std::vector<std::wstring_view>{L"甲方"} &&
          differences(labels[1]) == std::vector<std::wstring_view>{L"乙方"} && differences(labels[2]).empty(),
          "same names match case-insensitively and only the differing directory components are accented");
    check(differences(labels[3]).empty() && labels[4].directory == L"C:\\" && labels[5].directory.empty(),
          "unique names have no accent, drive root is preserved and a filename-only caption has no guessed path");
    check(labels[6].name == L"未命名 [2]" && labels[6].directory.empty() &&
          labels[7].directory == L"\\\\server\\share\\work" && labels[8].name == L"unexpected title",
          "preserve duplicate untitled labels, UNC paths and unsupported captions");
    const auto peers = tabLabels(std::vector<Tab>{
        {1, L"a.txt [C:\\A\\common\\X\\docs] - Notepad4", L""},
        {2, L"a.txt [C:\\B\\common\\Y\\docs] - Notepad4", L""},
        {3, L"a.txt [D:\\B\\common\\Y\\docs] - Notepad4", L""},
    });
    check(differences(peers[0]) == std::vector<std::wstring_view>{L"C:", L"A", L"X"} &&
          differences(peers[1]) == std::vector<std::wstring_view>{L"C:", L"B", L"Y"} &&
          differences(peers[2]) == std::vector<std::wstring_view>{L"D:", L"B", L"Y"},
          "drives and multiple diverging levels are accented while shared folder components are left intact");
    const auto samePath = tabLabels(std::vector<Tab>{
        {1, L"README.md [D:\\一个项目] - Notepad4", L""},
        {2, L"d:\\一个项目\\readme.md - Notepad4", L""},
    });
    check(differences(samePath[0]).empty() && differences(samePath[1]).empty(),
          "a directory shown in two title formats or drive cases has no differences");
}
