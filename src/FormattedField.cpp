#include "stdafx.h"
#include "toolbox.h"
#include "FormattedField.h"
#include "cfield.h"

bool CFormattedField::IsComplete() const
{
    return source.begin == 0 && source.end == source.field->GetLength();
}

bool CFormattedField::StartsParagraph() const
{
    return !inlineReference && (role == ExampleRole::Translation || source.field->pmkr()->bParStyle());
}

const Str8& ExportStyleName(const CMarker& marker)
{
    const Str8& name = marker.sFieldName();
    return name.IsEmpty() || name == "*" ? marker.sMarker() : name;
}

std::string ExportUniqueStyleName(const CMarker* marker, const char* generated,
    std::set<std::string>& usedNames)
{
    if (generated)
    {
        if (std::string(generated) == "AlphabeticDivider") return "Tbx Alphabetic Divider";
        if (std::string(generated) == "ExampleNumber") return "Tbx Example Number";
        return std::string("Tbx ") + generated;
    }
    std::string name = std::string("Tbx ") + (const char*)ExportStyleName(*marker);
    // Word shares a name space for paragraph and character styles. Reserve
    // Toolbox's generated paragraph styles as well as unique marker names.
    const auto base = name;
    for (int n = 2; name == "Tbx Alphabetic Divider" || name == "Tbx Example Number" ||
         !usedNames.insert(name).second; ++n)
        name = base + " " + std::to_string(n);
    return name;
}

CFormattedField FormatField(CFieldSpan selection)
{
    const auto field = selection.field;
    const char* text = field->sContents();
    const int length = field->GetLength();
    ASSERT(0 <= selection.begin && selection.begin <= selection.end && selection.end <= length);
    CFormattedField result{selection, {}};
    const CMarker* base = field->pmkr();
    const auto markers = base->pmkrsetMyOwner();

    if (selection.begin == selection.end)
        return result;
    if (field->sContents().Find('|') == -1)
    {
        result.runs.push_back({selection, base});
        return result;
    }

    // Match braces first so an unclosed style never consumes the rest of the field.
    std::vector<int> closing;
    std::vector<int> openings;
    for (int i = 0; i < length; ++i)
    {
        if (text[i] == '{')
        {
            if (closing.empty()) closing.resize(length, -1);
            openings.push_back(i);
        }
        else if (text[i] == '}' && !openings.empty())
        {
            closing[openings.back()] = i;
            openings.pop_back();
        }
    }

    struct Scope { int end; const CMarker* style; };
    std::vector<Scope> scopes{{length, base}};
    int begin = 0;
    auto emit = [&](int end) {
        int left = __max(begin, selection.begin);
        int right = __min(end, selection.end);
        if (left < right)
            result.runs.push_back({{field, left, right}, scopes.back().style});
    };

    for (int i = 0; i < selection.end; ++i)
    {
        if (i == scopes.back().end)
        {
            emit(i);
            scopes.pop_back();
            begin = i + 1;
            continue;
        }
        if (text[i] != '|')
            continue;

        int brace = i + 1;
        while (brace < length && text[brace] != '{' && text[brace] != '|' && text[brace] != '}')
            ++brace;
        if (brace == length || text[brace] != '{' || brace == i + 1)
            continue;
        if (closing[brace] < 0)
            break;
        auto style = markers->pmkrSearchForWholeSubString(text + i + 1, brace - i - 1);
        if (!style || !style->bCharStyle())
        {
            // Keep the entire unknown or paragraph-style span literal.
            i = closing[brace];
            continue;
        }
        emit(i);
        scopes.push_back({closing[brace], style});
        begin = brace + 1;
        i = brace;
    }
    emit(selection.end);
    return result;
}


std::vector<CDisplayRun> CFormattedField::DisplayRuns(bool convertLegacy) const
{
    std::vector<CDisplayRun> result;
    auto append = [&](const CMarker* style, const std::string& text) {
        if (text.empty()) return;
        if (!result.empty() && result.back().style == style)
            result.back().text += text;
        else
            result.push_back({style, text});
    };
    const auto base = source.field->pmkr();
    // Only convert source bytes. Generated punctuation is already UTF-8.
    auto appendSource = [&](const CMarker* style, const std::string& text) {
        const auto language = style->plng();
        if (!convertLegacy || !language || language->bUnicodeLang() || text.empty())
        {
            append(style, text);
            return;
        }
        int chars = MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        std::wstring wide(chars, L'\0');
        MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), wide.data(), chars);
        int bytes = WideCharToMultiByte(CP_UTF8, 0, wide.data(), chars, nullptr, 0, nullptr, nullptr);
        std::string utf8(bytes, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), chars, utf8.data(), bytes, nullptr, nullptr);
        append(style, utf8);
    };
    append(base, prefix);
    size_t offset = 0;
    bool closeInserted = false;
    bool space = false;
    bool boundary = prefix == "-" || prefix == "=";
    for (const auto& run : runs)
    {
        const char* data = run.source.field->sContents();
        if (!normalizeSpacing)
        {
            const size_t length = run.source.end - run.source.begin;
            if (!closeInserted && suffixOffset >= offset && suffixOffset < offset + length)
            {
                size_t split = suffixOffset - offset;
                appendSource(run.style, std::string(data + run.source.begin, split));
                append(base, suffix);
                appendSource(run.style, std::string(data + run.source.begin + split, length - split));
                closeInserted = true;
            }
            else
                appendSource(run.style, std::string(data + run.source.begin, length));
            offset += length;
            continue;
        }
        // Alignment padding is not part of a word. Keep affix/clitic punctuation
        // even where a style boundary falls in the middle of the word.
        std::string visible;
        for (int i = run.source.begin; i < run.source.end; ++i)
        {
            const char c = data[i];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
            {
                space = true;
                continue;
            }
            const bool affix = c == '-' || c == '=';
            if (space && !boundary && !affix && (!visible.empty() || !result.empty()))
                visible += ' ';
            space = false;
            boundary = affix;
            visible += c;
        }
        appendSource(run.style, visible);
    }
    // Trailing field whitespace is source formatting, including blank lines
    // before the next marker. Keep explicit selection boundaries within a field
    // and leave internal spaces and line breaks intact.
    if (source.end == source.field->GetLength())
    {
        while (!result.empty())
        {
            auto& text = result.back().text;
            const auto last = text.find_last_not_of(" \t\r\n");
            if (last != std::string::npos)
            {
                text.resize(last + 1);
                break;
            }
            result.pop_back();
        }
    }
    if (!closeInserted)
        append(base, suffix);
    return result;
}

