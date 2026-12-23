#include "stdafx.h"
#include "toolbox.h"
#include "RtfClipboardWriter.h"
#include "mkr.h"
#include "tools.h"
#include <algorithm>

namespace {
std::string RtfText(const std::string& text, bool name = false)
{
    if (text.empty()) return {};
    int chars = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(chars, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), chars);
    std::string result;
    for (size_t i = 0; i < wide.size(); ++i)
    {
        unsigned int c = wide[i];
        if (c == '\\' || c == '{' || c == '}')
        {
            result += '\\';
            result += static_cast<char>(c);
        }
        else if (c == '\r' || c == '\n')
        {
            if (c == '\r' && i + 1 < wide.size() && wide[i + 1] == '\n') ++i;
            result += name ? " " : "\\line ";
        }
        else if (c == '\t') result += name ? " " : "\\tab ";
        else if (c >= 32 && c < 127 && !(name && c == ';')) result += static_cast<char>(c);
        else if (c >= 32)
        {
            // RTF encodes signed UTF-16 units, including both halves of a surrogate pair.
            const int unit = c >= 32768 ? static_cast<int>(c) - 65536 : static_cast<int>(c);
            result += "\\u" + std::to_string(unit) + "?";
        }
    }
    return result;
}

bool RightToLeft(const CMarker* marker)
{
    return marker && marker->plng() && marker->plng()->bRightToLeft();
}
}

std::string& CRtfClipboardWriter::Output()
{
    return inRow ? rowCells.back().text : body;
}

std::string CRtfClipboardWriter::FontProperties(const CMarker* marker)
{
    if (!marker || (marker->bUsingDefaultFont() && !marker->plng())) return {};
    const auto font = marker->pfnt();
    LOGFONTW lf{};
    if (!font || !font->GetSafeHandle() || !GetObjectW(font->GetSafeHandle(), sizeof(lf), &lf)) return {};

    const std::string face(sUTF8(CString(lf.lfFaceName)));
    const auto number = static_cast<int>(fonts.size());
    const auto inserted = fonts.emplace(face, number);
    const auto id = std::to_string(inserted.first->second);
    if (inserted.second)
        fontTable += "{\\f" + id + "\\fnil\\fcharset" + std::to_string(lf.lfCharSet) +
            " " + RtfText(face, true) + ";}";
    // Associated font properties must follow the script selector. In
    // particular Writer imports an unqualified \\af into the Western slot.
    std::string complex = "\\rtlch\\fcs1\\af" + id;
    std::string western = "\\ltrch\\fcs0\\f" + id;
    if (lf.lfHeight < 0)
    {
        HDC dc = GetDC(nullptr);
        if (dc)
        {
            const auto size = std::to_string(MulDiv(-lf.lfHeight, 144, GetDeviceCaps(dc, LOGPIXELSY)));
            ReleaseDC(nullptr, dc);
            complex += "\\afs" + size;
            western += "\\fs" + size;
        }
    }
    if (lf.lfWeight >= FW_BOLD)
    {
        complex += "\\ab";
        western += "\\b";
    }
    if (lf.lfItalic)
    {
        complex += "\\ai";
        western += "\\i";
    }
    if (lf.lfUnderline) western += "\\ul";
    // Toolbox has one configured font per marker. Match DOCX by assigning
    // that font to Western, complex-script and East Asian text.
    return complex + western + "\\dbch\\af" + id + "\\hich\\af" + id + "\\loch\\f" + id;
}

int CRtfClipboardWriter::Style(const CMarker* marker, bool paragraph, const char* generated)
{
    const std::string key = generated ? generated : std::string(paragraph ? "P:" : "C:") + (const char*)marker->sMarker();
    auto found = styles.find(key);
    if (found != styles.end()) return found->second;
    const int number = static_cast<int>(styles.size()) + 1;
    styles.emplace(key, number);
    const auto id = std::to_string(number);
    const auto name = ExportUniqueStyleName(marker, generated, styleNames);
    styleTable += paragraph ? "{\\s" + id + "\\sbasedon0\\snext" + id
                            : "{\\*\\cs" + id + "\\additive";
    styleTable += FontProperties(marker) + " " + RtfText(name, true) + ";}";
    return number;
}

void CRtfClipboardWriter::StartParagraph(const CMarker* marker, bool rightAligned, int extraLineTwips)
{
    auto& output = Output();
    output += "\\pard\\plain";
    if (marker && marker->bParStyle())
    {
        output += "\\s" + std::to_string(Style(marker, true));
        // RTF repeats the style's formatting properties when applying a style.
        output += FontProperties(marker);
    }
    if (RightToLeft(marker)) output += "\\rtlpar";
    else output += rightAligned ? "\\ltrpar\\qr" : "\\ltrpar\\ql";
    if (inRow) output += "\\intbl\\sb0\\sa" + std::to_string(extraLineTwips);
    output += ' ';
}

void CRtfClipboardWriter::EndParagraph()
{
    Output() += "\\par\n";
}

void CRtfClipboardWriter::Text(const std::string& text)
{
    Output() += RtfText(text);
}

void CRtfClipboardWriter::Run(const CFormattedField& field, const CDisplayRun& run)
{
    auto& output = Output();
    output += '{';
    if (run.style->bCharStyle())
    {
        output += "\\cs" + std::to_string(Style(run.style, false));
        output += FontProperties(run.style);
    }
    if (field.italic) output += "\\rtlch\\fcs1\\ai\\ltrch\\fcs0\\i";
    output += RightToLeft(run.style) ? "\\rtlch " : "\\ltrch ";
    Text(run.text);
    output += '}';
}

void CRtfClipboardWriter::NumberPlaceholder()
{
    Output() += "\\s" + std::to_string(Style(nullptr, true, "ExampleNumber")) + "\\intbl ()";
}

void CRtfClipboardWriter::SeparateTables()
{
    body += "\\pard\\plain\\fs2\\sl-20\\slmult0\\sb0\\sa0\\par\n";
}

void CRtfClipboardWriter::StartRow(bool rightToLeft, int indent, int width)
{
    inRow = true;
    reverseRow = rightToLeft;
    cellBoundary = indent;
    rowCells.clear();
    rowDefinition = "\\trowd\\trgaph0\\trql\\trautofit0\\trleft" + std::to_string(indent) +
        "\\trftsWidth3\\trwWidth" + std::to_string(width) +
        "\\trpaddl0\\trpaddfl3\\trpaddr0\\trpaddfr3";
    // Keep the table itself left-to-right in Word and Writer. Only its
    // cells and paragraphs need to reflect the direction of the source.
    rowDefinition += "\\ltrrow";
}

void CRtfClipboardWriter::StartCell(const CMarker* marker, const std::vector<int>& columns, size_t first,
    size_t span, int gap, bool rightToLeft, int extraLineTwips)
{
    // Keep the underlying grid even when a whole-word tier spans morphemes.
    auto& cell = rowCells.emplace_back();
    for (size_t j = 0; j < span; ++j)
        cell.widths.push_back(__max(1, columns[first + j] + (j + 1 == span ? gap : 0)));
    StartParagraph(marker, rightToLeft, extraLineTwips);
    cellParagraph = cell.text;
}

void CRtfClipboardWriter::EndCell()
{
    auto& cell = rowCells.back();
    cell.text += "\\cell\n";
    for (size_t j = 1; j < cell.widths.size(); ++j)
        cell.text += cellParagraph + "\\cell\n";
}

void CRtfClipboardWriter::EndRow()
{
    // Convert the logical traversal into physical display order. Reverse
    // the grid within merged cells as well as the cells themselves.
    if (reverseRow) std::reverse(rowCells.begin(), rowCells.end());
    for (auto& cell : rowCells)
    {
        if (reverseRow) std::reverse(cell.widths.begin(), cell.widths.end());
        for (size_t j = 0; j < cell.widths.size(); ++j)
        {
            if (cell.widths.size() > 1) rowDefinition += j == 0 ? "\\clmgf" : "\\clmrg";
            const int width = cell.widths[j];
            cellBoundary += width;
            rowDefinition += "\\clvertalt\\clNoWrap\\clpadl0\\clpadfl3\\clpadr0\\clpadfr3\\clftsWidth3\\clwWidth" +
                std::to_string(width) + "\\cellx" + std::to_string(cellBoundary);
        }
    }
    body += rowDefinition + "\n";
    for (const auto& cell : rowCells) body += cell.text;
    body += "\\row\n";
    inRow = false;
}

std::string CRtfClipboardWriter::Content() const
{
    const bool endsWithTable = body.size() >= 5 && body.compare(body.size() - 5, 5, "\\row\n") == 0;
    return "{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc1\n{\\fonttbl" + fontTable + "}\n{\\stylesheet" +
        styleTable + "}\n" + body + (endsWithTable ? "\\pard\\plain\\par\n}" : "}");
}
