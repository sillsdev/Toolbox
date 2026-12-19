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
};

using CMeasureCell = std::function<int(const CFormattedField&)>;

std::vector<CInterlinearLine> WrapInterlinear(const CFormattedBundle& words,
    const CFormattingProfile& profile, int targetWidth);
std::vector<CInterlinearLine> WrapInterlinear(const CFormattedBundle& words,
    const CFormattingProfile& profile, int targetWidth,
    const CMeasureCell& measure);

