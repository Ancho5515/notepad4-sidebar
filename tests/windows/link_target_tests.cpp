#include "link_target.h"

#include <cstdlib>
#include <iostream>
#include <string_view>

using namespace sidebar;

void check(bool pass, const char* message) {
    if (pass) return;
    std::cerr << message << '\n';
    std::exit(1);
}

int main() {
    constexpr std::wstring_view document = L"notes [draft].md [D:\\docs [版本]\\working]";
    const auto resolves = [](std::wstring_view href, std::wstring_view source,
                             LinkKind kind, std::wstring_view value) {
        const auto link = resolveLink(href, source);
        return link && link->kind == kind && link->value == value;
    };

    check(linkFragment(L"#81-设置亮度") == L"81-设置亮度" &&
          linkFragment(L"#%E6%A6%82%E8%BF%B0") == L"概述" &&
          linkFragment(L"#") == L"", "internal fragments accept Unicode, UTF-8 escapes and document top");
    check(!linkFragment(L"#%zz") && !linkFragment(L"#%00") && !linkFragment(L"#%C0%AF") &&
          !linkFragment(L"page.md#heading") && !linkFragment(L"http://example.invalid/#heading"),
          "only valid fragments of the current document navigate in the preview");

    check(resolves(L"HTTPS://example.invalid/page?a=1&b=%20#part", L"notes.md", LinkKind::Web,
                   L"HTTPS://example.invalid/page?a=1&b=%20#part"), "web link retains its query and fragment");
    check(resolves(L"http://127.0.0.1:8123/", {}, LinkKind::Web, L"http://127.0.0.1:8123/"),
          "loopback URL retains its port");
    check(resolves(L"../附件/%E8%AF%B4%E6%98%8E%20%231.md?view=1#heading", document, LinkKind::Local,
                   L"D:\\docs [版本]\\附件\\说明 #1.md"), "relative link uses the bracketed title directory and decodes UTF-8");
    check(resolves(L"sub/./a%25b.txt", L"D:\\docs\\notes.md", LinkKind::Local, L"D:\\docs\\sub\\a%b.txt"),
          "full document path supplies the directory for a relative link");
    check(resolves(L"file:///D:/files/notes%20%F0%9F%98%80.md", L"notes.md", LinkKind::Local,
                   L"D:\\files\\notes 😀.md"), "file URL decodes spaces and supplementary Unicode characters");
    check(resolves(L"FILE://LOCALHOST/D:/files/目录", {}, LinkKind::Local, L"D:\\files\\目录"),
          "localhost file URL resolves to a local drive");
    check(resolves(L"D:\\files\\sub\\..\\draft.txt", {}, LinkKind::Local, L"D:\\files\\draft.txt"),
          "native absolute path resolves without a document directory");
    check(resolves(L"D:/", {}, LinkKind::Local, L"D:\\"), "drive roots are valid Explorer destinations");

    check(!resolveLink(L"relative.md", L"notes.md") &&
          !resolveLink(L"relative.md", L"notes.md [\\\\server\\share]"),
          "relative links require a local absolute directory in the document title");
    for (const std::wstring_view href : {L"", L"#heading", L"https:///missing-host", L"http://user@/missing-host",
                                         L"https://example.invalid/quote\"", L"https://example.invalid/line\n",
                                         L"mailto:user@example.invalid", L"custom:thing", L"file:relative.md",
                                         L"file://server/share/file.txt", L"file:////server/share/file.txt",
                                         L"//server/share/file.txt", L"\\\\server\\share\\file.txt",
                                         L"%5C%5Cserver%5Cshare%5Cfile.txt", L"\\\\?\\D:\\files\\draft.txt",
                                         L"\\\\.\\COM1", L"/no-drive.txt", L"D:drive-relative.txt",
                                         L"draft.txt:secret", L"draft.txt%3Asecret", L"file:///D:/draft.txt%3Asecret",
                                         L"foo%00.md", L"foo%09.md", L"foo%zz.md", L"foo%C0%AF.md", L"foo%2A.md",
                                         L"NUL.txt", L"hidden/Com¹.txt", L"trailing. /x"}) {
        if (resolveLink(href, document)) {
            std::wcerr << L"invalid destination accepted: " << href << L'\n';
            return 1;
        }
    }
    constexpr wchar_t embedded[] = L"https://example.invalid/\0suffix";
    check(!resolveLink({embedded, sizeof(embedded) / sizeof(wchar_t) - 1}, document), "reject embedded NUL");

    check(!openLink({LinkKind::Web, L"file:///D:/ignored"}) &&
          !openLink({LinkKind::Local, L"relative.md"}), "Shell only receives supported absolute targets");
}
