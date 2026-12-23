#include "stdafx.h"
#include "toolbox.h"
#include "ClipboardWriter.h"
#include "RtfClipboardWriter.h"
#include "InterlinearLayout.h"
#include "cfield.h"
#include "lng.h"
#include "tools.h"
#include <objbase.h>
#include <algorithm>
#include <map>
#include <memory>
#include <numeric>
#include <set>

namespace {
std::string Escape(const std::string& text)
{
    std::string result;
    for (char c : text)
    {
        switch (c)
        {
        case '&': result += "&amp;"; break;
        case '<': result += "&lt;"; break;
        case '>': result += "&gt;"; break;
        case '"': result += "&quot;"; break;
        case '\'': result += "&#39;"; break;
        default: result += c;
        }
    }
    return result;
}

std::string Points(int twips)
{
    return std::to_string(twips / 20) + "." +
        std::to_string(100 + (twips % 20) * 5).substr(1) + "pt";
}

// HTML width attributes use CSS pixels (96 per inch, or 15 twips per pixel).
// Round up so the attribute does not remove the glyph clearance from the layout.
std::string PixelWidth(int twips)
{
    return std::to_string((twips + 14) / 15);
}

bool RightToLeft(const CMarker* marker)
{
    return marker->plng() && marker->plng()->bRightToLeft();
}

std::string Direction(bool rtl)
{
    return rtl ? "rtl" : "ltr";
}

// Quote CSS strings in both the stylesheet and inline style attributes.
// Escape '<' so a font or style name cannot close the HTML style element.
std::string CssString(const std::string& value, char quote = '\'')
{
    constexpr char hex[] = "0123456789abcdef";
    std::string result(1, quote);
    for (unsigned char c : value)
    {
        if (c < 32 || c == '<' || c == '>')
        {
            result += '\\';
            result += hex[c >> 4];
            result += hex[c & 15];
            result += ' ';
        }
        else
        {
            if (c == '\\' || c == quote) result += '\\';
            result += static_cast<char>(c);
        }
    }
    return result + quote;
}

struct ClipboardFont
{
    std::string face;
    int halfPoints = 0;
    bool bold = false, italic = false, underline = false;
};

ClipboardFont MarkerFont(const CMarker* marker)
{
    ClipboardFont result;
    const auto font = marker && (!marker->bUsingDefaultFont() || marker->plng()) ? marker->pfnt() : nullptr;
    LOGFONTW lf{};
    if (font && font->GetSafeHandle() && GetObjectW(font->GetSafeHandle(), sizeof(lf), &lf))
    {
        result.face = std::string(sUTF8(CString(lf.lfFaceName)));
        result.bold = lf.lfWeight >= FW_BOLD;
        result.italic = lf.lfItalic != 0;
        result.underline = lf.lfUnderline != 0;
        if (lf.lfHeight < 0)
        {
            HDC dc = GetDC(nullptr);
            if (dc)
            {
                result.halfPoints = MulDiv(-lf.lfHeight, 144, GetDeviceCaps(dc, LOGPIXELSY));
                ReleaseDC(nullptr, dc);
            }
        }
    }
    return result;
}

std::string FontStyle(const ClipboardFont& font, bool italic)
{
    std::string style;
    if (!font.face.empty())
    {
        const auto face = CssString(font.face);
        style += "font-family:" + face + ";";
        style += font.bold ? "font-weight:bold;" : "font-weight:normal;";
        style += "mso-bidi-font-family:" + face + ";mso-fareast-font-family:" + face + ";";
        style += font.bold ? "mso-bidi-font-weight:bold;" : "mso-bidi-font-weight:normal;";
        if (font.halfPoints > 0)
        {
            const auto size = Points(10 * font.halfPoints);
            style += "font-size:" + size + ";mso-bidi-font-size:" + size + ";";
        }
        if (font.underline) style += "text-decoration:underline;";
        italic = italic || font.italic;
    }
    style += italic ? "font-style:italic;" : "font-style:normal;";
    style += italic ? "mso-bidi-font-style:italic;" : "mso-bidi-font-style:normal;";
    return style;
}

std::string JsonString(const std::string& value)
{
    constexpr char hex[] = "0123456789abcdef";
    std::string result = "\"";
    for (unsigned char c : value)
    {
        if (c < 32)
        {
            result += "\\u00";
            result += hex[c >> 4];
            result += hex[c & 15];
        }
        else
        {
            if (c == '\\' || c == '"') result += '\\';
            result += static_cast<char>(c);
        }
    }
    return result + "\"";
}

struct HtmlStyle
{
    std::string id, name, definition;
    bool paragraph;

    std::string AttributeName() const
    {
        return paragraph ? "data-ccp-parastyle" : "data-ccp-charstyle";
    }

    std::string Reference() const
    {
        return " " + AttributeName() + "=\"" + Escape(name) + "\"";
    }
};

// Word Online's clipboard uses a serialized style object in addition to the
// name on text spans. These property IDs come from observed Word Online HTML
// and the tested clipboard example. Keep CSS for visual properties as well.
std::string WordOnlineStyleDefinition(const HtmlStyle& style, const ClipboardFont& font)
{
    GUID guid;
    wchar_t token[40];
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, token, 40))
        return {};
    const auto objectId = std::string(sUTF8(CString(token))).substr(1, 36) + "|1";

    std::string properties;
    auto property = [&](int key, const std::string& value) {
        if (!properties.empty()) properties += ',';
        properties += std::to_string(key) + "," + JsonString(value);
    };
    property(469775450, style.name); // displayed style name
    property(201340122, style.paragraph ? "2" : "1"); // paragraph or character
    property(134233614, "true"); // custom style
    property(469778129, style.id); // style identifier
    property(335572020, "1");
    property(469778324, style.paragraph ? "Normal" : "Default Paragraph Font"); // base style
    if (!font.face.empty())
    {
        // A Toolbox marker supplies a single font for every script category.
        for (int key : {469777841, 469777842, 469777843, 469777844, 469769226})
            property(key, font.face);
        if (font.halfPoints > 0)
            property(268442635, std::to_string(font.halfPoints));
        if (font.bold) property(134224900, "true");
        // Font metadata also present in Word Online's style definitions.
        property(201342446, "1");
        property(201342447, "5");
        property(201342448, "3");
        property(201342449, "1");
        property(201341986, "1");
    }
    return "{\"ObjectId\":" + JsonString(objectId) +
        ",\"ClassId\":1073872969,\"Properties\":[" + properties + "]}";
}

// Render all representations in a single traversal of the formatted layout.
class ClipboardWriter
{
    std::string body, plain, styleSheet;
    std::map<std::string, HtmlStyle> styles;
    const HtmlStyle* paragraphStyle = nullptr;
    std::set<std::string> styleNames, classNames;
    CRtfClipboardWriter rtf;
    bool hasLine = false;

    const HtmlStyle& StyleClass(const CMarker* marker, bool paragraph, const char* generated = nullptr)
    {
        const std::string key = generated ? generated :
            std::string(paragraph ? "P:" : "C:") + (const char*)marker->sMarker();
        auto found = styles.find(key);
        if (found != styles.end()) return found->second;

        const auto name = ExportUniqueStyleName(marker, generated, styleNames);
        // Use Word-like class names based on the displayed style name, with
        // a separate unique CSS identifier when names sanitize identically.
        std::string base;
        for (unsigned char c : name)
        {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9'))
                base += static_cast<char>(c);
            else if (c != ' ')
                base += '_';
        }
        std::string id = base;
        for (int n = 2; !classNames.insert(id).second; ++n)
            id = base + "_" + std::to_string(n);
        const auto font = MarkerFont(marker);
        HtmlStyle style{id, name, {}, paragraph};
        style.definition = WordOnlineStyleDefinition(style, font);

        styleSheet += std::string(paragraph ? "p." : "span.") + id +
            "{mso-style-name:" + CssString(name, '"') + ";mso-style-type:" +
            (paragraph ? "paragraph;" : "character;");
        if (marker) styleSheet += FontStyle(font, false);
        styleSheet += "}\n";
        return styles.emplace(key, std::move(style)).first->second;
    }

    void StartLine()
    {
        if (hasLine) plain += "\r\n";
        hasLine = true;
    }

    void Text(const std::string& text)
    {
        for (size_t i = 0; i < text.size(); ++i)
        {
            unsigned char c = text[i];
            if (c == '\r' || c == '\n')
            {
                if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
                body += "<br>";
                plain += "\r\n";
            }
            else if (c == '\t')
            {
                body += "&#9;";
                plain += '\t';
            }
            else if (c >= 32)
            {
                // Preserve repeated spacing even in importers that disregard white-space.
                if (c == ' ' && i + 1 < text.size() && text[i + 1] == ' ')
                    body += "&nbsp;";
                else
                {
                    switch (c)
                    {
                    case '&': body += "&amp;"; break;
                    case '<': body += "&lt;"; break;
                    case '>': body += "&gt;"; break;
                    default: body += static_cast<char>(c);
                    }
                }
                plain += static_cast<char>(c);
            }
        }
    }

    void Runs(const CFormattedField& field)
    {
        for (const auto& run : field.DisplayRuns(true))
        {
            rtf.Run(field, run);
            body += "<span dir=\"" + Direction(RightToLeft(run.style)) + "\"";
            const HtmlStyle* characterStyle = nullptr;
            if (run.style->bCharStyle())
            {
                characterStyle = &StyleClass(run.style, false);
                body += " class=\"" + characterStyle->id + "\"";
            }
            // Keep inline formatting as a fallback for importers that discard
            // the stylesheet in the CF_HTML context.
            body += " style=\"" +
                Escape(FontStyle(MarkerFont(run.style), field.italic)) + "\"";
            if (paragraphStyle) body += paragraphStyle->Reference();
            if (characterStyle) body += characterStyle->Reference();
            body += '>';
            Text(run.text);
            body += "</span>";
        }
    }

    void StartParagraph(const CMarker* marker, const std::string& style = {},
        const char* generated = nullptr, bool useMarkerStyle = true)
    {
        body += "<p dir=\"" + Direction(RightToLeft(marker)) + "\"";
        paragraphStyle = nullptr;
        if (generated)
            paragraphStyle = &StyleClass(nullptr, true, generated);
        else if (useMarkerStyle && marker->bParStyle())
            paragraphStyle = &StyleClass(marker, true);
        if (paragraphStyle) body += " class=\"" + paragraphStyle->id + "\"";
        body += " style=\"direction:" + Direction(RightToLeft(marker)) +
            ";margin:0;white-space:pre-wrap;" + Escape(FontStyle(MarkerFont(marker), false)) + style + "\">";
    }

    void Table(const CFormattedBundle& words, const CInterlinearLine& line,
        const CFormattingProfile& profile)
    {
        const auto rows = InterlinearRows(words, line, profile);
        if (rows.empty()) return;
        const bool numbered = words[line.first].numberPlaceholder;
        const int indent = profile.indentTwips;
        const int tableWidth = line.width - (numbered ? 0 : indent);
        // Word Online anchors an RTL HTML table to the right margin. Use a
        // left-to-right HTML grid with its columns in physical display order.
        body += "<table dir=\"ltr\" width=\"" + PixelWidth(tableWidth) +
            "\" border=\"0\" cellspacing=\"0\" cellpadding=\"0\" style=\"border-collapse:collapse;"
            "direction:ltr;table-layout:fixed;width:" +
            Points(tableWidth) + ";";
        if (!numbered && indent)
            body += "margin-left:" + Points(indent) + ";";
        body += "\"><colgroup>";
        std::vector<int> htmlColumns;
        if (numbered) htmlColumns.push_back(indent);
        for (size_t i = line.first; i < line.end; ++i)
        {
            const auto& columns = line.columns[i - line.first];
            for (size_t j = 0; j < columns.size(); ++j)
                htmlColumns.push_back(columns[j] + (i + 1 < line.end && j + 1 == columns.size() ? profile.wordGapTwips : 0));
        }
        if (line.rightToLeft) std::reverse(htmlColumns.begin(), htmlColumns.end());
        for (int width : htmlColumns)
            body += "<col width=\"" + PixelWidth(width) + "\" style=\"width:" + Points(width) + "\">";
        body += "</colgroup><tbody>";
        for (const auto& tier : rows)
        {
            StartLine();
            rtf.StartRow(line.rightToLeft, numbered ? 0 : indent, tableWidth);
            body += "<tr>";
            bool firstCell = true;
            std::vector<std::string> htmlCells;
            size_t htmlCellStart = body.size();
            auto cell = [&](int width, size_t span, const CMarker* marker, bool numberCell = false) {
                htmlCellStart = body.size();
                if (!firstCell) plain += '\t';
                firstCell = false;
                const bool rtl = RightToLeft(marker);
                // Word Online drops zero-valued HTML cell padding and then
                // inherits the destination table style's 108-twip side margins.
                // Give both sides a small explicit margin within the grid width.
                const int padding = __min(15, width / 2); // one CSS pixel per side
                const int contentWidth = width - 2 * padding;
                // Word Online adds about 18 pixels to each explicitly sized
                // cell during HTML paste. It uses the CSS width in preference
                // to the HTML width attribute and column grid. Keep those full
                // widths for other importers, including LibreOffice Writer.
                constexpr int wordOnlineExtraWidth = 270;
                const int cssWidth = contentWidth > 15
                    ? __max(15, contentWidth - wordOnlineExtraWidth) : contentWidth;
                // Word may interpret physical right as the end of a bidi
                // paragraph. Let RTL text align to its own leading edge.
                const std::string align = rtl ? "start" : line.rightToLeft ? "right" : "left";
                body += "<td dir=\"" + Direction(rtl) + "\" colspan=\"" + std::to_string(span) +
                    "\" width=\"" + PixelWidth(contentWidth) + "\" nowrap=\"nowrap\"";
                if (!rtl) body += " align=\"" + align + "\"";
                body += " style=\"width:" + Points(cssWidth) + ";border:none;padding:0;" +
                    "padding-left:" + Points(padding) + ";padding-right:" + Points(padding) + ";" +
                    "vertical-align:top;text-align:" + align + ";white-space:nowrap;\">";
                StartParagraph(marker, "margin-bottom:" + Points(profile.extraLineTwips) +
                    ";text-align:" + align + ";white-space:nowrap;",
                    numberCell && tier.field == rows.front().field ? "ExampleNumber" : nullptr,
                    !numberCell);
            };
            auto endCell = [&]() {
                rtf.EndCell();
                body += "</p></td>";
                if (line.rightToLeft)
                {
                    htmlCells.push_back(body.substr(htmlCellStart));
                    body.resize(htmlCellStart);
                }
            };
            const auto marker = tier.field->pmkr();
            if (numbered)
            {
                rtf.StartCell(nullptr, {indent}, 0, 1, 0, line.rightToLeft, profile.extraLineTwips);
                cell(indent, 1, marker, true);
                if (tier.field == rows.front().field)
                {
                    rtf.NumberPlaceholder();
                    body += "<span" + paragraphStyle->Reference() + ">";
                    Text("()");
                    body += "</span>";
                }
                endCell();
            }
            for (size_t i = line.first; i < line.end; ++i)
            {
                const auto& word = words[i];
                const auto& columns = line.columns[i - line.first];
                const bool split = columns.size() > 1 && tier.morpheme;
                const size_t count = split ? columns.size() : 1;
                for (size_t j = 0; j < count; ++j)
                {
                    const auto span = split ? 1 : columns.size();
                    const int width = split ? columns[j] : std::accumulate(columns.begin(), columns.end(), 0);
                    const int gap = i + 1 < line.end && j + 1 == count ? profile.wordGapTwips : 0;
                    rtf.StartCell(marker, columns, split ? j : 0, span, gap, line.rightToLeft, profile.extraLineTwips);
                    cell(width + gap, span, marker);
                    auto emit = [&](const CFormattedTiers& fields) {
                        for (const auto& field : fields)
                            if (field.source.field == tier.field) Runs(field);
                    };
                    if (split)
                        emit(word.morphemes[line.MorphemeIndex(word, j)]);
                    else
                    {
                        emit(word.tiers);
                        for (const auto& morph : word.morphemes) emit(morph);
                    }
                    endCell();
                    plain.append(span - 1, '\t');
                }
            }
            // Keep plain text in logical order. The RTF writer independently
            // rearranges its cells to match this physical HTML grid.
            for (auto it = htmlCells.rbegin(); it != htmlCells.rend(); ++it)
                body += *it;
            rtf.EndRow();
            body += "</tr>";
        }
        body += "</tbody></table>";
    }

public:
    void Append(const CFormattedRecord& record, const CFormattingProfile& profile, int widthTwips)
    {
        bool open = false;
        for (const auto& block : record)
        {
            if (auto field = std::get_if<CFormattedField>(&block))
            {
                if (open && field->StartsParagraph())
                {
                    rtf.EndParagraph();
                    body += "</p>";
                    open = false;
                }
                if (!open)
                {
                    StartLine();
                    rtf.StartParagraph(field->source.field->pmkr());
                    StartParagraph(field->source.field->pmkr());
                }
                else
                {
                    rtf.Text(" ");
                    Text(" ");
                }
                Runs(*field);
                open = true;
                continue;
            }
            if (open)
            {
                rtf.EndParagraph();
                body += "</p>";
            }
            open = false;
            const auto& words = std::get<CFormattedBundle>(block);
            if (words.empty()) continue;
            for (const auto& above : words.front().above)
            {
                StartLine();
                rtf.StartParagraph(above.source.field->pmkr());
                StartParagraph(above.source.field->pmkr());
                Runs(above);
                rtf.EndParagraph();
                body += "</p>";
            }
            constexpr int endAllowance = 80;
            for (auto& line : WrapInterlinear(words, profile, widthTwips - endAllowance, LegacyText::ConvertToUnicode))
            {
                line.columns.back().back() += endAllowance;
                line.width += endAllowance;
                // Keep adjacent tables with different grids distinct in Word.
                if (body.size() >= 8 && body.compare(body.size() - 8, 8, "</table>") == 0)
                {
                    rtf.SeparateTables();
                    body += "<p style=\"margin:0;font-size:1pt;line-height:1pt;\">&nbsp;</p>";
                }
                Table(words, line, profile);
            }
        }
        if (open)
        {
            rtf.EndParagraph();
            body += "</p>";
        }
    }

    CClipboardContent Content() const
    {
        // CF_HTML offsets are UTF-8 byte offsets from the start of the header.
        std::string html = "Version:1.0\r\nStartHTML:0000000000\r\nEndHTML:0000000000\r\n"
            "StartFragment:0000000000\r\nEndFragment:0000000000\r\n";
        const auto startHtml = html.size();
        html += "<html><head><meta charset=\"utf-8\">";
        if (!styleSheet.empty()) html += "<style>\n" + styleSheet + "</style>";
        html += "</head><body><!--StartFragment-->";
        const auto startFragment = html.size();
        std::string fragment = body;
        // RTL cells are serialized in physical order, so attach each
        // definition to its first reference in the finished HTML fragment.
        for (const auto& entry : styles)
        {
            const auto& style = entry.second;
            const auto reference = style.Reference();
            const auto at = fragment.find(reference);
            if (at != std::string::npos && !style.definition.empty())
                fragment.insert(at + reference.size(),
                    " " + style.AttributeName() + "-defn=\"" + Escape(style.definition) + "\"");
        }
        html += fragment;
        const auto endFragment = html.size();
        html += "<!--EndFragment--></body></html>";
        auto offset = [&](const std::string& label, size_t value) {
            const auto digits = std::to_string(value);
            html.replace(html.find(label) + label.size(), 10, std::string(10 - digits.size(), '0') + digits);
        };
        offset("StartHTML:", startHtml);
        offset("EndHTML:", html.size());
        offset("StartFragment:", startFragment);
        offset("EndFragment:", endFragment);

        int chars = MultiByteToWideChar(CP_UTF8, 0, plain.data(), static_cast<int>(plain.size()), nullptr, 0);
        std::wstring text(chars, L'\0');
        if (chars) MultiByteToWideChar(CP_UTF8, 0, plain.data(), static_cast<int>(plain.size()), text.data(), chars);
        return {rtf.Content(), std::move(html), std::move(text)};
    }
};

using GlobalBuffer = std::unique_ptr<void, decltype(&::GlobalFree)>;

GlobalBuffer CopyBuffer(const void* data, size_t bytes)
{
    GlobalBuffer buffer(::GlobalAlloc(GMEM_MOVEABLE, bytes), ::GlobalFree);
    if (!buffer) return buffer;
    auto memory = ::GlobalLock(buffer.get());
    if (!memory)
    {
        buffer.reset();
        return buffer;
    }
    memcpy(memory, data, bytes);
    ::GlobalUnlock(buffer.get());
    return buffer;
}
}

CClipboardContent FormatClipboard(const CFormattedRecord& record,
    const CFormattingProfile& profile, int widthTwips)
{
    ClipboardWriter writer;
    writer.Append(record, profile, widthTwips);
    return writer.Content();
}

bool CClipboardContent::Publish(HWND owner, UINT toolboxFormat, const Str8& original) const
{
    const UINT rtfFormat = ::RegisterClipboardFormatW(L"Rich Text Format");
    const UINT htmlFormat = ::RegisterClipboardFormatW(L"HTML Format");
    auto rich = CopyBuffer(rtf.c_str(), rtf.size() + 1);
    auto web = CopyBuffer(html.c_str(), html.size() + 1);
    auto unicode = CopyBuffer(text.c_str(), (text.size() + 1) * sizeof(wchar_t));
    auto internal = CopyBuffer(static_cast<const char*>(original), original.GetLength() + 1);
    if (!rtfFormat || !htmlFormat || !toolboxFormat || !rich || !web || !unicode ||
        !internal || !::OpenClipboard(owner)) return false;
    bool rtfSet = false, htmlSet = false, textSet = false, internalSet = false;
    if (::EmptyClipboard())
    {
        // Desktop word processors can select the RTF representation for named
        // styles; browser paste continues to have the HTML representation.
        rtfSet = ::SetClipboardData(rtfFormat, rich.get()) != nullptr;
        if (rtfSet) rich.release();
        htmlSet = ::SetClipboardData(htmlFormat, web.get()) != nullptr;
        if (htmlSet) web.release();
        textSet = ::SetClipboardData(CF_UNICODETEXT, unicode.get()) != nullptr;
        if (textSet) unicode.release();
        // Toolbox pastes this exact source selection, including its markers
        // and character-style markup, ahead of any standard clipboard format.
        internalSet = ::SetClipboardData(toolboxFormat, internal.get()) != nullptr;
        if (internalSet) internal.release();
    }
    ::CloseClipboard();
    return rtfSet && htmlSet && textSet && internalSet;
}
