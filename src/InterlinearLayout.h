#pragma once

#include "RecordFormatter.h"
#include <functional>

// Half-open word ranges into the original bundle. All dimensions are in twips.
struct CInterlinearLine
{
    size_t first;
    size_t end;
    int width;
    std::vector<std::vector<int>> columns; // one or more column widths per word
    bool rightToLeft = false;

    // Map a grid column within a word to the logical morpheme index.
    size_t MorphemeIndex(const CFormattedWord& word, size_t column) const;
};

struct CInterlinearRow
{
    const CField* field;
    ExampleRole role;
    bool morpheme;
};

std::vector<CInterlinearRow> InterlinearRows(const CFormattedBundle& words,
    const CInterlinearLine& line, const CFormattingProfile& profile);

using CMeasureCell = std::function<int(const CFormattedField&)>;
enum class LegacyText { Preserve, ConvertToUnicode };

std::vector<CInterlinearLine> WrapInterlinear(const CFormattedBundle& words,
    const CFormattingProfile& profile, int targetWidth, LegacyText legacy = LegacyText::Preserve);
std::vector<CInterlinearLine> WrapInterlinear(const CFormattedBundle& words,
    const CFormattingProfile& profile, int targetWidth,
    const CMeasureCell& measure);

