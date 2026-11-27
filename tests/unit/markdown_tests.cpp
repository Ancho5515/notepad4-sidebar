#include "markdown.h"

#include <cstdlib>
#include <iostream>

using namespace sidebar;

void check(bool pass, const char* message) {
    if (pass) return;
    std::cerr << message << '\n';
    std::exit(1);
}

int main() {
    check(markdownDocument(L"* README.MD [D:\\docs [版本]] - Notepad4") == L"README.MD [D:\\docs [版本]]",
          "mixed-case extension and directory survive the editor's dirty marker");
    check(markdownDocument(L"D:\\docs\\notes.md (只读文件) - Notepad4") == L"D:\\docs\\notes.md",
          "full-path caption with the read-only suffix");
    check(markdownDocument(L"draft.md - test.md - Notepad4") == L"draft.md - test.md", "use the final app suffix");
    check(markdownDocument(L"fake.md.txt [C:\\docs\\other.md] - Notepad4").empty() &&
          markdownDocument(L"fake.txt [C:\\docs.md] - Notepad4").empty() &&
          markdownDocument(L"未命名 - Notepad4").empty(), "only the document's actual extension enables a preview");

    const auto example = L"# 一级 😀\r\n\r\n**bold** and *italic* &amp; &#x6211;\n\n"
                                    L"5. [x] done\n6. next\n\n> quote\n\n| a | b |\n| - | - |\n| values | 2 |\n\n"
                                    L"```txt\n\\field {literal}\n```\n\n"
                         L"[link](https://example.invalid/?x=1&amp;y=2) ![diagram](file:///never-load.png)\n\n"
                         L"<script>do not execute</script>";
    const auto rendered = renderMarkdown(example, 400, Appearance::Light);
    const auto& rtf = rendered.rtf;
    const auto has = [&](std::string_view needle) { return rtf.find(needle) != std::string::npos; };
    check(rtf.starts_with("{\\rtf1") && has("\\fs44") && has("\\u19968?") &&
          has("\\u-10179?\\u-8704?"), "styled headings preserve CJK and surrogate pairs");
    check(has("{\\b bold}") && has("{\\i italic}") && has(" & \\u25105?"), "inline styles and decoded entities");
    check(has("5. \\u9745?") && has("6. next") && has("quote") && has("\\trowd") && has("\\cellx"),
          "render task lists, quotes and tables");
    check(has("\\\\field \\{literal\\}"),
          "RTF control syntax from the editor stays literal");
    check(has("{\\field{\\*\\fldinst HYPERLINK") && has("link") && has("diagram") && !has("example.invalid") &&
          !has("never-load.png") && has("<script>do not execute</script>"),
          "HTML and image alt text stay literal; RTF only contains a generated link identifier");
    check(rendered.links == std::vector<std::wstring>{L"https://example.invalid/?x=1&y=2"},
          "the destination preserves Unicode and decodes Markdown entities outside RTF");
    const auto dark = renderMarkdown(example, 400, Appearance::Dark);
    check(dark.rtf.find("\\red235\\green239\\blue248;") != std::string::npos && dark.rtf != rtf && dark.links == rendered.links,
          "changing appearance regenerates foreground colors without changing link targets");

    const auto sections = renderMarkdown(L"[目录](#1-概述) [编码链接](#%E9%87%8D%E5%A4%8D-2)\n\n"
        L"## 1\\. *概述*\n\n### 16.1 开启 / 关闭\n\n"
        L"WebSocket &amp; **状态**\n----------------------\n\n"
        L"```txt\n## 示例里的标题\n```\n\n"
        L"## 重复\n\n## 重复-1\n\n## 重复\n\n## `参数_A`（示例）\n", 400, Appearance::Light);
    check(sections.headings == std::vector<std::wstring>{L"1-概述", L"161-开启--关闭", L"websocket--状态",
            L"重复", L"重复-1", L"重复-2", L"参数_a示例"}, "anchor IDs follow parsed headings, Unicode, punctuation and duplicates");
    check(sections.links == std::vector<std::wstring>{L"#1-概述", L"#%E9%87%8D%E5%A4%8D-2"},
          "inline anchors keep their original fragment for click dispatch");
}
