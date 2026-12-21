#include "stdafx.h"
#include "toolbox.h"
#include "DocxWriter.h"
#include "InterlinearLayout.h"
#include "cfield.h"
#include "lng.h"
#include <atlbase.h>
#include <msopc.h>
#include <algorithm>
#include <numeric>
#include "tools.h"

namespace {
using Styles = CDocxStyles;

std::string Attribute(const char* value)
{
    std::string escaped;
    for (; *value; ++value)
        switch (*value)
        {
        case '&': escaped += "&amp;"; break;
        case '<': escaped += "&lt;"; break;
        case '>': escaped += "&gt;"; break;
        case '"': escaped += "&quot;"; break;
        default: if (static_cast<unsigned char>(*value) >= 32) escaped += *value;
        }
    return escaped;
}

const char* RoleName(ExampleRole role)
{
    switch (role)
    {
    case ExampleRole::Text: return "ExampleTx";
    case ExampleRole::Breakdown: return "ExampleMb";
    case ExampleRole::Gloss: return "ExampleGe";
    case ExampleRole::PartOfSpeech: return "ExamplePs";
    case ExampleRole::Translation: return "ExampleFt";
    case ExampleRole::Reference: return "ExampleRef";
    default: return nullptr;
    }
}

std::string Style(Styles& styles, const CMarker* marker, bool paragraph, const char* role = nullptr)
{
    std::string key = role ? role : std::string(paragraph ? "P:" : "C:") + (const char*)marker->sMarker();
    auto found = styles.ids.find(key);
    if (found != styles.ids.end()) return found->second;
    std::string id = role ? role : "Tbx" + std::to_string(styles.ids.size() + 1);
    const bool divider = role && std::string(role) == "AlphabeticDivider";
    std::string name = divider ? "Alphabetic Divider" : (role ? role : (const char*)ExportStyleName(*marker));
    if (!role)
    {
        // Word shares a name space for paragraph and character styles.
        if (name == "Normal" || name == "Alphabetic Divider" || name.find("Example") == 0)
            name = "Toolbox " + name;
        const auto base = name;
        for (int n = 2; !styles.names.insert(name).second; ++n)
            name = base + " " + std::to_string(n);
    }
    std::string xml = "<w:style w:type=\"" + std::string(paragraph ? "paragraph" : "character") +
        "\" w:styleId=\"" + id + "\"><w:name w:val=\"" + Attribute(name.c_str()) + "\"/>";
    if (divider)
        xml += "<w:pPr><w:keepNext/><w:spacing w:before=\"120\" w:after=\"60\"/><w:jc w:val=\"center\"/></w:pPr>";
    xml += "<w:rPr>";
    if (divider) xml += "<w:b/><w:bCs/>";
    if (marker && (!marker->bUsingDefaultFont() || marker->plng()))
    {
        auto font = marker->pfnt();
        LOGFONTW lf{};
        if (font && font->GetSafeHandle() && GetObjectW(font->GetSafeHandle(), sizeof(lf), &lf))
        {
            auto face = Attribute(sUTF8(CString(lf.lfFaceName)));
            xml += "<w:rFonts w:ascii=\"" + face + "\" w:hAnsi=\"" + face + "\" w:eastAsia=\"" + face + "\" w:cs=\"" + face + "\"/>";
            if (lf.lfWeight >= FW_BOLD && !divider) xml += "<w:b/><w:bCs/>";
            if (lf.lfItalic) xml += "<w:i/><w:iCs/>";
            if (lf.lfHeight < 0)
            {
                HDC screen = GetDC(nullptr);
                if (screen)
                {
                    int size = MulDiv(-lf.lfHeight, 144, GetDeviceCaps(screen, LOGPIXELSY));
                    ReleaseDC(nullptr, screen);
                    xml += "<w:sz w:val=\"" + std::to_string(size) + "\"/><w:szCs w:val=\"" + std::to_string(size) + "\"/>";
                }
            }
        }
    }
    xml += "</w:rPr></w:style>";
    styles.ids.emplace(key, id);
    styles.xml += xml;
    return id;
}

void Text(std::string& xml, const std::string& text, bool italic, const std::string& style = {})
{
    xml += "<w:r>";
    if (italic || !style.empty())
    {
        xml += "<w:rPr>";
        if (!style.empty()) xml += "<w:rStyle w:val=\"" + style + "\"/>";
        if (italic) xml += "<w:i/><w:iCs/>";
        xml += "</w:rPr>";
    }
    xml += "<w:t xml:space=\"preserve\">";
    for (size_t i = 0; i < text.size(); ++i)
    {
        unsigned char c = text[i];
        switch (c)
        {
        case '&': xml += "&amp;"; break;
        case '<': xml += "&lt;"; break;
        case '>': xml += "&gt;"; break;
        case '\r':
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
            [[fallthrough]];
        case '\n': xml += "</w:t><w:br/><w:t xml:space=\"preserve\">"; break;
        case '\t': xml += "</w:t><w:tab/><w:t xml:space=\"preserve\">"; break;
        default:
            if (c >= 32) xml += static_cast<char>(c);
        }
    }
    xml += "</w:t></w:r>";
}

void Runs(std::string& xml, const CFormattedField& field, Styles& styles)
{
    for (const auto& run : field.DisplayRuns())
    {
        auto role = run.style == field.source.field->pmkr() ? RoleName(field.role) : nullptr;
        std::string style;
        if (role || run.style->bCharStyle())
            style = Style(styles, run.style, false, role);
        Text(xml, run.text, field.italic, style);
    }
}

void Paragraph(std::string& xml, const CFormattedField& field, Styles& styles)
{
    auto marker = field.source.field->pmkr();
    xml += "<w:p><w:pPr>";
    if (marker->bParStyle())
        xml += "<w:pStyle w:val=\"" + Style(styles, marker, true) + "\"/>";
    if (marker->plng() && marker->plng()->bRightToLeft()) xml += "<w:bidi/>";
    xml += "</w:pPr>";
    Runs(xml, field, styles);
    xml += "</w:p>";
}

using Row = const CField*;

bool RightToLeft(Row row)
{
    auto language = row->pmkr()->plng();
    return language && language->bRightToLeft();
}

template<class Visit>
void VisitCells(const CFormattedWord& word, Visit visit)
{
    for (const auto& tier : word.tiers) visit(tier);
    for (const auto& morph : word.morphemes)
        for (const auto& tier : morph) visit(tier);
}

void Table(std::string& xml, const CFormattedBundle& words, const CInterlinearLine& line,
           const CFormattingProfile& profile, Styles& styles)
{
    const auto rows = InterlinearRows(words, line, profile);
    if (rows.empty()) return;

    const bool numbered = words[line.first].numberPlaceholder;
    const int indent = profile.indentTwips;
    const int width = line.width - (numbered ? 0 : indent);
    // Keep logical word order in XML. Shared layout accounts for the
    // direction of the grid and the morphemes within each word.
    xml += "<w:tbl><w:tblPr>";
    const bool rtlGrid = line.rightToLeft;
    if (rtlGrid) xml += "<w:bidiVisual/>";
    xml += "<w:tblW w:w=\"" + std::to_string(width) + "\" w:type=\"dxa\"/>";
    if (!numbered && indent)
        xml += "<w:tblInd w:w=\"" + std::to_string(indent) + "\" w:type=\"dxa\"/>";
    xml += "<w:tblLayout w:type=\"fixed\"/><w:tblCellMar><w:left w:w=\"0\" w:type=\"dxa\"/>"
           "<w:right w:w=\"0\" w:type=\"dxa\"/></w:tblCellMar></w:tblPr><w:tblGrid>";
    if (numbered) xml += "<w:gridCol w:w=\"" + std::to_string(indent) + "\"/>";
    for (size_t i = line.first; i < line.end; ++i)
    {
        const auto& columns = line.columns[i - line.first];
        for (size_t j = 0; j < columns.size(); ++j)
        {
            int gap = i + 1 < line.end && j + 1 == columns.size() ? profile.wordGapTwips : 0;
            xml += "<w:gridCol w:w=\"" + std::to_string(columns[j] + gap) + "\"/>";
        }
    }
    xml += "</w:tblGrid>";
    for (const auto& tier : rows)
    {
        const auto row = tier.field;
        xml += "<w:tr>";
        if (numbered)
        {
            xml += "<w:tc><w:tcPr><w:tcW w:w=\"" + std::to_string(indent) +
                   "\" w:type=\"dxa\"/></w:tcPr><w:p>";
            if (row == rows.front().field) Text(xml, "()", false, Style(styles, nullptr, false, "ExampleParend"));
            xml += "</w:p></w:tc>";
        }
        for (size_t i = line.first; i < line.end; ++i)
        {
            const auto& word = words[i];
            const auto& columns = line.columns[i - line.first];
            const bool split = columns.size() > 1 && tier.morpheme;
            const size_t count = split ? columns.size() : 1;
            for (size_t j = 0; j < count; ++j)
            {
                int width = split ? columns[j] : std::accumulate(columns.begin(), columns.end(), 0);
                const int gap = i + 1 < line.end && j + 1 == count ? profile.wordGapTwips : 0;
                xml += "<w:tc><w:tcPr><w:tcW w:w=\"" + std::to_string(width + gap) + "\" w:type=\"dxa\"/>";
                if (!split && columns.size() > 1)
                    xml += "<w:gridSpan w:val=\"" + std::to_string(columns.size()) + "\"/>";
                xml += "</w:tcPr><w:p><w:pPr>";
                if (row->pmkr()->bParStyle())
                    xml += "<w:pStyle w:val=\"" + Style(styles, row->pmkr(), true) + "\"/>";
                const bool rtlRow = RightToLeft(row);
                if (rtlRow) xml += "<w:bidi/>";
                else if (rtlGrid) xml += "<w:bidi w:val=\"0\"/>";
                xml += "<w:spacing w:before=\"0\" w:after=\"" + std::to_string(profile.extraLineTwips) +
                       "\"/>";
                if (rtlGrid && !rtlRow) xml += "<w:jc w:val=\"right\"/>";
                xml += "</w:pPr>";
                auto emit = [&](const CFormattedField& field) {
                    if (field.source.field == row) Runs(xml, field, styles);
                };
                if (split)
                    for (const auto& field : word.morphemes[line.MorphemeIndex(word, j)]) emit(field);
                else
                    VisitCells(word, emit);
                xml += "</w:p></w:tc>";
            }
        }
        xml += "</w:tr>";
    }
    xml += "</w:tbl>";
}
}

void CDocxWriter::Append(const CFormattedRecord& record, const CFormattingProfile& profile, int widthTwips)
{
    bool open = false;
    for (const auto& block : record)
    {
        if (auto field = std::get_if<CFormattedField>(&block))
        {
            if (open && field->StartsParagraph())
            {
                body += "</w:p>";
                open = false;
            }
            if (!open)
            {
                body += "<w:p>";
                if (field->source.field->pmkr()->bParStyle())
                    body += "<w:pPr><w:pStyle w:val=\"" +
                        Style(styles, field->source.field->pmkr(), true) + "\"/></w:pPr>";
            }
            else Text(body, " ", false);
            Runs(body, *field, styles);
            open = true;
            continue;
        }
        if (open) body += "</w:p>";
        open = false;
        const auto& words = std::get<CFormattedBundle>(block);
        if (words.empty()) continue;
        for (const auto& above : words.front().above) Paragraph(body, above, styles);
        // The last cell has no interword gap. Word Online's editor can
        // wrap a final full-width glyph even when reading view fits it.
        constexpr int endAllowance = 80; // four points, once per line
        for (auto& line : WrapInterlinear(words, profile, widthTwips - endAllowance))
        {
            line.columns.back().back() += endAllowance;
            line.width += endAllowance;
            // Adjacent Word tables otherwise merge even if their grids differ.
            if (body.size() >= 8 && body.compare(body.size() - 8, 8, "</w:tbl>") == 0)
                body += "<w:p><w:pPr><w:spacing w:line=\"20\" w:lineRule=\"exact\"/></w:pPr></w:p>";
            Table(body, words, line, profile, styles);
        }
    }
    if (open) body += "</w:p>";
}

void CDocxWriter::AppendAlphabeticDivider(const Str8& heading, const CMarker* marker)
{
    const auto style = Style(styles, marker, true, "AlphabeticDivider");
    body += "<w:p><w:pPr><w:pStyle w:val=\"" + style + "\"/>";
    if (marker && marker->plng() && marker->plng()->bRightToLeft()) body += "<w:bidi/>";
    body += "</w:pPr>";
    Text(body, std::string(heading), false);
    body += "</w:p>";
}

HRESULT CDocxWriter::Write(IStream* destination) const
{
    if (!destination) return E_POINTER;
    const std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
        "<w:body>" + body + "<w:sectPr><w:pgSz w:w=\"12240\" w:h=\"15840\"/>"
        "<w:pgMar w:top=\"1440\" w:right=\"1440\" w:bottom=\"1440\" w:left=\"1440\" "
        "w:header=\"720\" w:footer=\"720\" w:gutter=\"0\"/></w:sectPr></w:body></w:document>";
    CComPtr<IOpcFactory> factory;
    CComPtr<IOpcPackage> package;
    CComPtr<IOpcPartUri> uri;
    CComPtr<IOpcPartSet> parts;
    CComPtr<IOpcPart> part;
    CComPtr<IOpcRelationshipSet> relationships;
    CComPtr<IOpcRelationship> relationship;
    CComPtr<IStream> content;
    HRESULT hr = factory.CoCreateInstance(__uuidof(OpcFactory), nullptr, CLSCTX_INPROC_SERVER);
    if (SUCCEEDED(hr)) hr = factory->CreatePackage(&package);
    if (SUCCEEDED(hr)) hr = factory->CreatePartUri(L"/word/document.xml", &uri);
    if (SUCCEEDED(hr)) hr = package->GetPartSet(&parts);
    if (SUCCEEDED(hr)) hr = parts->CreatePart(uri,
        L"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml",
        OPC_COMPRESSION_NORMAL, &part);
    if (SUCCEEDED(hr)) hr = package->GetRelationshipSet(&relationships);
    if (SUCCEEDED(hr)) hr = relationships->CreateRelationship(nullptr,
        L"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument",
        uri, OPC_URI_TARGET_MODE_INTERNAL, &relationship);
    if (SUCCEEDED(hr)) hr = part->GetContentStream(&content);
    ULONG written = 0;
    if (SUCCEEDED(hr)) hr = content->Write(xml.data(), static_cast<ULONG>(xml.size()), &written);
    if (FAILED(hr)) return hr;
    if (written != xml.size()) return STG_E_WRITEFAULT;
    content.Release();
    CComPtr<IOpcPartUri> styleUri;
    CComPtr<IOpcPart> stylePart;
    CComPtr<IOpcRelationshipSet> styleLinks;
    CComPtr<IOpcRelationship> styleLink;
    const std::string styleXml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        "<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">" +
        styles.xml + "</w:styles>";
    hr = factory->CreatePartUri(L"/word/styles.xml", &styleUri);
    if (SUCCEEDED(hr)) hr = parts->CreatePart(styleUri,
        L"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml",
        OPC_COMPRESSION_NORMAL, &stylePart);
    if (SUCCEEDED(hr)) hr = part->GetRelationshipSet(&styleLinks);
    if (SUCCEEDED(hr)) hr = styleLinks->CreateRelationship(nullptr,
        L"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles",
        styleUri, OPC_URI_TARGET_MODE_INTERNAL, &styleLink);
    if (SUCCEEDED(hr)) hr = stylePart->GetContentStream(&content);
    if (SUCCEEDED(hr)) hr = content->Write(styleXml.data(), static_cast<ULONG>(styleXml.size()), &written);
    if (FAILED(hr)) return hr;
    if (written != styleXml.size()) return STG_E_WRITEFAULT;
    content.Release();
    return factory->WritePackageToStream(package, OPC_WRITE_DEFAULT, destination);
}
