#include "stdafx.h"
#include "toolbox.h"
#include "InterlinearLayout.h"
#include "cfield.h"
#include <numeric>
#include <memory>

namespace {
int MeasureCellTwips(HDC dc, const CFormattedField& cell)
{
    if (!dc)
        return 0;
    int twips = 0;
    const int dpi = ::GetDeviceCaps(dc, LOGPIXELSY);
    for (const auto& run : cell.DisplayRuns())
    {
        const int length = static_cast<int>(run.text.size());
        std::wstring text(length, L'\0');
        const int chars = MultiByteToWideChar(CP_UTF8, 0, run.text.data(), length, text.data(), length);
        // A marker can precede initialization of its default language.
        const CFont* font = run.style->bUsingDefaultFont() && !run.style->plng()
            ? nullptr : run.style->pfnt();
        HGDIOBJ handle = font ? font->GetSafeHandle() : nullptr;
        if (!handle)
            handle = ::GetStockObject(DEFAULT_GUI_FONT);
        LOGFONTW definition{};
        // Measure at one device unit per twip, using the half-point size
        // written to DOCX. Screen-size rounding loses width on short labels.
        HFONT scaled = nullptr;
        if (::GetObjectW(handle, sizeof(definition), &definition))
        {
            if (cell.italic) definition.lfItalic = TRUE;
            definition.lfHeight = definition.lfHeight < 0
                ? -10 * MulDiv(-definition.lfHeight, 144, dpi) : -240;
            definition.lfWidth = 0;
            scaled = ::CreateFontIndirectW(&definition);
        }
        HGDIOBJ old = ::SelectObject(dc, scaled ? scaled : handle);
        SIZE size{};
        if (chars && ::GetTextExtentPoint32W(dc, text.data(), chars, &size))
            twips += scaled && old ? size.cx : MulDiv(size.cx, 1440, dpi);
        if (old)
            ::SelectObject(dc, old);
        if (scaled)
            ::DeleteObject(scaled);
    }
    // Reserve 1.5 points plus 8% once per cell for glyph overhang,
    // rounding and differences between Writer and Word.
    return twips ? twips + 30 + MulDiv(twips, 8, 100) : 0;
}

std::vector<int> WordColumns(const CFormattedWord& word, const CFormattingProfile& profile,
                             const CMeasureCell& measure)
{
    int spanning = 0;
    for (const auto& tier : word.tiers)
    {
        const int width = measure(tier);
        spanning = __max(spanning, width);
    }
    std::vector<int> columns;
    for (const auto& morph : word.morphemes)
    {
        int widest = 0;
        for (const auto& tier : morph)
        {
            const int width = measure(tier);
            widest = __max(widest, width);
        }
        columns.push_back(widest);
    }
    int total = std::accumulate(columns.begin(), columns.end(), 0);
    if (!profile.alignMorphemes || columns.empty())
        return {__max(spanning, total)};
    // Distribute any extra width required by a spanning word across its cells.
    int extra = __max(0, spanning - total);
    int remaining = static_cast<int>(columns.size());
    for (auto& width : columns)
    {
        int share = extra / remaining;
        --remaining;
        width += share;
        extra -= share;
    }
    return columns;
}
}

std::vector<CInterlinearLine> WrapInterlinear(const CFormattedBundle& words,
    const CFormattingProfile& profile, int targetWidth, const CMeasureCell& measure)
{
    std::vector<CInterlinearLine> lines;
    for (size_t i = 0; i < words.size(); ++i)
    {
        auto columns = WordColumns(words[i], profile, measure);
        int width = std::accumulate(columns.begin(), columns.end(), 0);
        // Always accept the first word, even if it exceeds the destination width.
        if (lines.empty() || words[i].breakBefore ||
            static_cast<long long>(lines.back().width) + profile.wordGapTwips + width > targetWidth)
            lines.push_back({i, i, profile.indentTwips, {}});
        auto& line = lines.back();
        if (i != line.first)
            line.width += profile.wordGapTwips;
        line.width += width;
        line.columns.push_back(std::move(columns));
        line.end = i + 1;
    }
    return lines;
}

std::vector<CInterlinearLine> WrapInterlinear(const CFormattedBundle& words,
    const CFormattingProfile& profile, int targetWidth)
{
    // Reuse one screen-compatible device context across all cells in this bundle.
    std::unique_ptr<std::remove_pointer_t<HDC>, decltype(&::DeleteDC)>
        context(::CreateCompatibleDC(nullptr), ::DeleteDC);
    return WrapInterlinear(words, profile, targetWidth, [&](const CFormattedField& cell) {
        return MeasureCellTwips(context.get(), cell);
    });
}

