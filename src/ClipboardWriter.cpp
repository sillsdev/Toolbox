#include "stdafx.h"
#include "toolbox.h"
#include "ClipboardWriter.h"
#include "RtfClipboardWriter.h"
#include "InterlinearLayout.h"
#include "cfield.h"
#include "lng.h"
#include "tools.h"
#include <algorithm>
#include <memory>
#include <numeric>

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

std::string FontStyle(const CMarker* marker, bool italic)
{
    std::string style;
    const auto font = !marker->bUsingDefaultFont() || marker->plng() ? marker->pfnt() : nullptr;
    LOGFONTW lf{};
    if (font && font->GetSafeHandle() && GetObjectW(font->GetSafeHandle(), sizeof(lf), &lf))
    {
        std::string face;
        for (char c : std::string(sUTF8(CString(lf.lfFaceName))))
        {
            if (c == '\\' || c == '\'') face += '\\';
            face += c;
        }
        style += "font-family:'" + face + "';";
        style += lf.lfWeight >= FW_BOLD ? "font-weight:bold;" : "font-weight:normal;";
        if (lf.lfHeight < 0)
        {
            HDC dc = GetDC(nullptr);
            if (dc)
            {
                style += "font-size:" + Points(10 * MulDiv(-lf.lfHeight, 144, GetDeviceCaps(dc, LOGPIXELSY))) + ";";
                ReleaseDC(nullptr, dc);
            }
        }
        if (lf.lfUnderline) style += "text-decoration:underline;";
        italic = italic || lf.lfItalic;
    }
    style += italic ? "font-style:italic;" : "font-style:normal;";
    return style;
}

// Render all representations in a single traversal of the formatted layout.
class ClipboardWriter
{
    std::string body, plain;
    CRtfClipboardWriter rtf;
    bool hasLine = false;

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
            body += "<span dir=\"" + Direction(RightToLeft(run.style)) + "\" style=\"" +
                Escape(FontStyle(run.style, field.italic)) + "\">";
            Text(run.text);
            body += "</span>";
        }
    }

    void StartParagraph(const CMarker* marker, const std::string& style = {})
    {
        body += "<p dir=\"" + Direction(RightToLeft(marker)) +
            "\" style=\"direction:" + Direction(RightToLeft(marker)) +
            ";margin:0;white-space:pre-wrap;" + Escape(FontStyle(marker, false)) + style + "\">";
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
            auto cell = [&](int width, size_t span, const CMarker* marker) {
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
                    ";text-align:" + align + ";white-space:nowrap;");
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
                cell(indent, 1, marker);
                if (tier.field == rows.front().field)
                {
                    rtf.NumberPlaceholder();
                    Text("()");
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
            // Preserve logical traversal for RTF and plain text. Only HTML
            // cells are rearranged to match the physical column order.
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
        html += "<html><head><meta charset=\"utf-8\"></head><body><!--StartFragment-->";
        const auto startFragment = html.size();
        html += body;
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

bool CClipboardContent::Publish(HWND owner) const
{
    const UINT rtfFormat = ::RegisterClipboardFormatW(L"Rich Text Format");
    const UINT htmlFormat = ::RegisterClipboardFormatW(L"HTML Format");
    auto rich = CopyBuffer(rtf.c_str(), rtf.size() + 1);
    auto web = CopyBuffer(html.c_str(), html.size() + 1);
    auto unicode = CopyBuffer(text.c_str(), (text.size() + 1) * sizeof(wchar_t));
    if (!rtfFormat || !htmlFormat || !rich || !web || !unicode || !::OpenClipboard(owner)) return false;
    bool rtfSet = false, htmlSet = false, textSet = false;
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
    }
    ::CloseClipboard();
    return rtfSet && htmlSet && textSet;
}
