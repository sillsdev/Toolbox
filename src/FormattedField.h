#pragma once

#include "InterlinearStructure.h"
#include <string>
#include <set>

// Source ranges stay valid until the original record is edited.
struct CFormattedRun
{
    CFieldSpan source;
    const CMarker* style;
};

struct CDisplayRun
{
    const CMarker* style;
    std::string text;
};

enum class ExampleRole { None, Text, Breakdown, Gloss, PartOfSpeech, Reference, Translation };

struct CFormattedField
{
    CFieldSpan source;
    std::vector<CFormattedRun> runs;

    // Generated punctuation is separate from the original styled runs.
    std::string prefix, suffix;
    size_t suffixOffset = std::string::npos;
    bool normalizeSpacing = false;
    bool italic = false;
    ExampleRole role = ExampleRole::None;
    bool inlineReference = false; // Reference moved to the end of a translation paragraph.

    std::vector<CDisplayRun> DisplayRuns(bool convertLegacy = false) const;
    bool IsComplete() const;
    bool StartsParagraph() const;
};

// Use the complete field for style context but emit only the selected range.
CFormattedField FormatField(CFieldSpan selection);
class Str8;
const Str8& ExportStyleName(const CMarker& marker);
std::string ExportUniqueStyleName(const CMarker* marker, const char* generated,
    std::set<std::string>& usedNames);

