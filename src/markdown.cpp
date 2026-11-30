#include "markdown.h"
#include "document_title.h"
#include "mermaid_picture.h"

#include <md4c.h>
#include <icu.h>
extern "C" {
#include <entity.h>
}

#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <utility>
#include <vector>

namespace sidebar {

std::wstring_view markdownDocument(std::wstring_view caption) {
    const auto document = splitDocumentTitle(caption).document;
    const auto file = splitDocumentPath(document).filename;
    if (file.size() >= 3 && file[file.size() - 3] == L'.' &&
        (file[file.size() - 2] == L'm' || file[file.size() - 2] == L'M') &&
        (file.back() == L'd' || file.back() == L'D')) return document;
    return {};
}

namespace {

std::array<unsigned, 2> entityCodePoints(std::wstring_view text) {
    char name[40];
    if (text.size() < 3 || text.size() >= sizeof(name)) return {};
    for (std::size_t i = 0; i < text.size(); ++i) name[i] = static_cast<char>(text[i]);
    if (text.starts_with(L"&#")) {
        const bool hex = text[2] == L'x' || text[2] == L'X';
        unsigned value{};
        const char* const end = name + text.size() - 1;
        const auto [after, error] = std::from_chars(name + (hex ? 3 : 2), end, value, hex ? 16 : 10);
        if (error == std::errc{} && after == end) return {value ? value : 0xfffd, 0};
    } else if (const auto match = entity_lookup(name, text.size())) {
        return {match->codepoints[0], match->codepoints[1]};
    }
    return {};
}

template<class Emit> void utf16(unsigned value, Emit emit) {
    if (value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) value = 0xfffd;
    if (value <= 0xffff) emit(static_cast<wchar_t>(value));
    else {
        value -= 0x10000;
        emit(static_cast<wchar_t>(0xd800 + (value >> 10)));
        emit(static_cast<wchar_t>(0xdc00 + (value & 0x3ff)));
    }
}

std::wstring linkText(const MD_ATTRIBUTE& attribute) {
    std::wstring result;
    result.reserve(attribute.size);
    const std::wstring_view text(attribute.text, attribute.size);
    for (std::size_t i = 0; attribute.substr_offsets && attribute.substr_offsets[i] < text.size(); ++i) {
        const auto begin = attribute.substr_offsets[i];
        const auto part = text.substr(begin, attribute.substr_offsets[i + 1] - begin);
        if (attribute.substr_types[i] == MD_TEXT_NULLCHAR) result += L'\0';
        else if (attribute.substr_types[i] == MD_TEXT_ENTITY) {
            const auto codePoints = entityCodePoints(part);
            if (!codePoints[0]) result += part;
            for (unsigned code : codePoints) if (code) utf16(code, [&](wchar_t c) { result += c; });
        } else result += part;
    }
    return result;
}

std::wstring headingId(std::wstring_view title) {
    while (!title.empty() && u_isUWhiteSpace(title.front())) title.remove_prefix(1);
    while (!title.empty() && u_isUWhiteSpace(title.back())) title.remove_suffix(1);
    std::wstring id;
    for (std::size_t i = 0; i < title.size();) {
        UChar32 c{};
        U16_NEXT(title, i, title.size(), c);
        if (c == L' ') id += L'-';
        else if (c == L'-' || c == L'_' || (U_GET_GC_MASK(c) & (U_GC_L_MASK | U_GC_M_MASK | U_GC_N_MASK))) {
            utf16(static_cast<unsigned>(u_tolower(c)), [&](wchar_t unit) { id += unit; });
        }
    }
    return id;
}

struct Rtf {
    std::string out = "{\\rtf1\\ansi\\uc1\\deff0"
                      "{\\fonttbl{\\f0 Segoe UI;}{\\f1 Consolas;}}{\\colortbl;";
    std::vector<std::wstring> links;
    std::vector<std::wstring> headings;
    std::map<std::wstring, unsigned> usedHeadingIds;
    std::wstring headingText;
    std::size_t linkUnits = 0;
    struct List { bool ordered; unsigned next; };
    std::vector<List> lists;
    unsigned quotes = 0, columns = 0, paragraphs = 0;
    int widthDip;
    Appearance appearance;
    int tableWidth;
    bool paragraph = false, opensWithBullet = false;
    bool inHeading = false;
    bool inMermaid = false;
    unsigned attemptedDiagrams = 0;
    std::size_t diagramBudget = 768 * 1024;
    std::wstring diagramSource;

    Rtf(int width, Appearance theme) : widthDip(width), appearance(theme), tableWidth(std::clamp(width - 36, 160, 4000) * 15) {
        const auto colors = palette(theme);
        for (auto color : {colors.text, colors.link, colors.secondary, colors.code}) {
            out += "\\red" + std::to_string(color.red) + "\\green" + std::to_string(color.green) +
                   "\\blue" + std::to_string(color.blue) + ';';
        }
        out += "}\n{\\stylesheet{\\s0 Normal;}";
        for (unsigned level = 1; level <= 6; ++level) {
            out += "{\\s" + std::to_string(level) + "\\outlinelevel" + std::to_string(level - 1) +
                   " Heading " + std::to_string(level) + ";}";
        }
        out += "}\n";
    }

    bool tooComplex() const { return out.size() > 2 * 1024 * 1024 || paragraphs > 6000 || columns > 32; }

    void codeUnit(unsigned unit) {
        out += "\\u";
        out += std::to_string(unit > 32767 ? static_cast<int>(unit) - 65536 : static_cast<int>(unit));
        out += '?';
    }

    void literal(std::wstring_view text) {
        for (const wchar_t c : text) {
            switch (c) {
            case L'\\': case L'{': case L'}': out += '\\'; out += static_cast<char>(c); break;
            case L'\n': out += "\\line "; break;
            case L'\t': out += "\\tab "; break;
            case L'\r': break;
            default:
                if (c >= 32 && c < 127) out += static_cast<char>(c);
                else if (c >= 127) codeUnit(c);
                break;
            }
        }
    }

    void entity(std::wstring_view text) {
        const auto codePoints = entityCodePoints(text);
        if (!codePoints[0]) return write(text);
        for (unsigned code : codePoints) if (code) utf16(code, [&](wchar_t c) { write({&c, 1}); });
    }

    void write(std::wstring_view text) {
        if (inHeading) headingText += text;
        literal(text);
    }

    void finishHeading() {
        auto id = headingId(headingText);
        auto [entry, unique] = usedHeadingIds.try_emplace(id, 0);
        if (!unique) {
            do { id = entry->first + L'-' + std::to_wstring(++entry->second); }
            while (!usedHeadingIds.try_emplace(id, 0).second);
        }
        headings.push_back(std::move(id));
        headingText.clear();
        inHeading = false;
    }

    void finishParagraph() {
        if (paragraph) out += "\\par\n";
        paragraph = opensWithBullet = false;
    }

    void startParagraph(unsigned headingLevel = 0) {
        finishParagraph();
        ++paragraphs;
        paragraph = true;
        out += "\\pard";
        if (headingLevel) out += "\\s" + std::to_string(headingLevel);
        out += "\\sa150\\f0\\fs22\\b0\\i0\\cf";
        out += quotes ? "3" : "1";
        out += "\\li" + std::to_string(360 * std::min<std::size_t>(lists.size() + quotes, 8)) + ' ';
    }

    void startRow() {
        out += "{\\trowd\\trgaph60\\trleft0";
        for (unsigned c = 1; c <= columns; ++c) {
            out += "\\clbrdrt\\brdrs\\brdrw8\\brdrcf3\\clbrdrl\\brdrs\\brdrw8\\brdrcf3"
                   "\\clbrdrb\\brdrs\\brdrw8\\brdrcf3\\clbrdrr\\brdrs\\brdrw8\\brdrcf3\\cellx";
            out += std::to_string(tableWidth * static_cast<int>(c) / static_cast<int>(columns));
        }
        out += '\n';
    }

    void startCode(const MD_BLOCK_CODE_DETAIL& code) {
        startParagraph();
        constexpr std::wstring_view name = L"mermaid";
        inMermaid = attemptedDiagrams < 12 && diagramBudget && code.fence_char && code.lang.size == name.size() &&
            std::equal(name.begin(), name.end(), code.lang.text, [](wchar_t expected, wchar_t given) {
                return given == expected || given == expected - (L'a' - L'A');
            });
        if (inMermaid) ++attemptedDiagrams;
        else out += "\\f1\\fs20\\highlight4 ";
    }

    void finishCode() {
        if (inMermaid) {
            const int indent = 24 * static_cast<int>(std::min<std::size_t>(lists.size() + quotes, 8));
            auto picture = mermaidPicture(diagramSource, widthDip - 44 - indent, appearance);
            if (!picture.empty() && picture.size() <= diagramBudget) {
                diagramBudget -= picture.size();
                out += picture;
            } else {
                out += "\\f1\\fs20\\highlight4 ";
                literal(diagramSource);
            }
            diagramSource.clear();
            inMermaid = false;
        }
        out += "\\highlight0 ";
        finishParagraph();
    }

    void enter(MD_BLOCKTYPE type, const void* detail) {
        switch (type) {
        case MD_BLOCK_QUOTE: finishParagraph(); ++quotes; break;
        case MD_BLOCK_UL: finishParagraph(); lists.push_back({false, 0}); break;
        case MD_BLOCK_OL: finishParagraph(); lists.push_back({true, static_cast<const MD_BLOCK_OL_DETAIL*>(detail)->start}); break;
        case MD_BLOCK_LI: {
            startParagraph();
            auto& list = lists.back();
            const auto& item = *static_cast<const MD_BLOCK_LI_DETAIL*>(detail);
            out += "\\fi-240 ";
            if (list.ordered) out += std::to_string(list.next++) + '.';
            if (list.ordered && item.is_task) out += ' ';
            if (item.is_task) codeUnit(item.task_mark == L' ' ? 9744u : 9745u);
            else if (!list.ordered) codeUnit(8226);
            out += ' ';
            opensWithBullet = true;
            break;
        }
        case MD_BLOCK_P:
            if (!opensWithBullet) startParagraph();
            opensWithBullet = false;
            break;
        case MD_BLOCK_H: {
            const auto level = static_cast<const MD_BLOCK_H_DETAIL*>(detail)->level;
            startParagraph(level);
            inHeading = true;
            constexpr int headingSizes[] = {44, 36, 30, 26, 24, 22};
            out += "\\sb140\\keepn\\b\\fs" + std::to_string(headingSizes[level - 1]) + ' ';
            break;
        }
        case MD_BLOCK_CODE: startCode(*static_cast<const MD_BLOCK_CODE_DETAIL*>(detail)); break;
        case MD_BLOCK_HR: startParagraph(); out += "\\brdrb\\brdrs\\brdrw12\\brdrcf3 "; finishParagraph(); break;
        case MD_BLOCK_TABLE: finishParagraph(); columns = static_cast<const MD_BLOCK_TABLE_DETAIL*>(detail)->col_count; break;
        case MD_BLOCK_TR: ++paragraphs; startRow(); break;
        case MD_BLOCK_TH: case MD_BLOCK_TD: {
            const auto alignment = static_cast<const MD_BLOCK_TD_DETAIL*>(detail)->align;
            out += "\\pard\\intbl\\f0\\fs20\\cf1";
            if (alignment == MD_ALIGN_CENTER) out += "\\qc";
            if (alignment == MD_ALIGN_RIGHT) out += "\\qr";
            out += type == MD_BLOCK_TH ? "\\b " : "\\b0 ";
            break;
        }
        default: break;
        }
    }

    void leave(MD_BLOCKTYPE type) {
        switch (type) {
        case MD_BLOCK_QUOTE: finishParagraph(); --quotes; break;
        case MD_BLOCK_UL: case MD_BLOCK_OL: finishParagraph(); lists.pop_back(); break;
        case MD_BLOCK_H: finishHeading(); finishParagraph(); break;
        case MD_BLOCK_P: case MD_BLOCK_LI: finishParagraph(); break;
        case MD_BLOCK_CODE: finishCode(); break;
        case MD_BLOCK_TH: case MD_BLOCK_TD: out += "\\cell "; break;
        case MD_BLOCK_TR: out += "\\row}\n"; break;
        case MD_BLOCK_TABLE: columns = 0; out += "\\pard\\par\n"; break;
        default: break;
        }
    }

    void span(MD_SPANTYPE type, const void* detail) {
        switch (type) {
        case MD_SPAN_EM: out += "{\\i "; break;
        case MD_SPAN_STRONG: out += "{\\b "; break;
        case MD_SPAN_CODE: out += "{\\f1\\highlight4 "; break;
        case MD_SPAN_DEL: out += "{\\strike "; break;
        case MD_SPAN_A: {
            const auto& href = static_cast<const MD_SPAN_A_DETAIL*>(detail)->href;
            out += "{\\field{\\*\\fldinst HYPERLINK \"";
            literal(markdownLinkPrefix);
            out += std::to_string(links.size()) + "\"}{\\fldrslt{\\ul\\cf2 ";
            if (href.size && href.size < 32768 && href.size <= markdownByteLimit - linkUnits) {
                linkUnits += href.size;
                links.push_back(linkText(href));
            } else links.emplace_back();
            break;
        }
        case MD_SPAN_IMG: out += "{\\i\\cf3 ["; break;
        default: out += '{'; break;
        }
    }

    void endSpan(MD_SPANTYPE type) {
        if (type == MD_SPAN_A) out += "}}}";
        else if (type == MD_SPAN_IMG) out += "]}";
        else out += '}';
    }

    void text(MD_TEXTTYPE type, std::wstring_view text) {
        if (inMermaid) {
            if (type == MD_TEXT_NULLCHAR) diagramSource += L'\ufffd';
            else diagramSource += text;
            return;
        }
        switch (type) {
        case MD_TEXT_SOFTBR: write(L" "); break;
        case MD_TEXT_BR:
            if (inHeading) headingText += L' ';
            out += "\\line ";
            break;
        case MD_TEXT_NULLCHAR: codeUnit(0xfffd); break;
        case MD_TEXT_ENTITY: entity(text); break;
        default: write(text); break;
        }
    }
};

template<class Operation> int emit(void* state, Operation operation) noexcept {
    auto& rtf = *static_cast<Rtf*>(state);
    try {
        operation(rtf);
        return rtf.tooComplex() ? 1 : 0;
    } catch (const std::bad_alloc&) {
        return 1;
    }
}

} // namespace

RenderedMarkdown renderMarkdown(std::wstring_view text, int widthDip, Appearance appearance) {
    if (text.size() > markdownByteLimit) return {};
    Rtf rtf(widthDip, appearance);
    const MD_PARSER parser{
        0, MD_DIALECT_GITHUB | MD_FLAG_NOHTML,
        [](MD_BLOCKTYPE type, void* detail, void* state) { return emit(state, [&](Rtf& r) { r.enter(type, detail); }); },
        [](MD_BLOCKTYPE type, void*, void* state) { return emit(state, [&](Rtf& r) { r.leave(type); }); },
        [](MD_SPANTYPE type, void* detail, void* state) { return emit(state, [&](Rtf& r) { r.span(type, detail); }); },
        [](MD_SPANTYPE type, void*, void* state) { return emit(state, [&](Rtf& r) { r.endSpan(type); }); },
        [](MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* state) {
            return emit(state, [&](Rtf& r) { r.text(type, {text, size}); });
        }, nullptr, nullptr
    };
    if (md_parse(text.empty() ? L"" : text.data(), static_cast<MD_SIZE>(text.size()), &parser, &rtf) != 0) return {};
    rtf.out += '}';
    return {std::move(rtf.out), std::move(rtf.links), std::move(rtf.headings)};
}

} // namespace sidebar
