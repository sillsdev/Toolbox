#pragma once

#include "FormattedField.h"
#include "FormattingProfile.h"
#include <variant>

class CRecord;
class CMarkerSubSet;

// Each cell retains its source offsets and the styles active at its boundaries.
using CFormattedTiers = std::vector<CFormattedField>;
struct CFormattedWord
{
    bool numberPlaceholder = false;
    bool breakBefore = false;
    CFormattedTiers above; // original text, on the first word of its bundle
    CFormattedTiers tiers;
    std::vector<CFormattedTiers> morphemes;
    const CMarker* morphemeSource = nullptr;
};

using CFormattedBundle = std::vector<CFormattedWord>;
using CFormattedBlock = std::variant<CFormattedField, CFormattedBundle>;
using CFormattedRecord = std::vector<CFormattedBlock>;

// Borrow the marker configuration and source fields for one formatting pass.
class CRecordFormatter
{
public:
    explicit CRecordFormatter(CInterlinearProcList* processes,
                              const CMarkerSubSet* included = nullptr,
                              const CFormattingProfile& settings = {});
    CFormattedRecord Format(CRecord& record) const;
    // Half-open selection within one record, as used by CShwView.
    CFormattedRecord FormatSelection(const CRecPos& begin, const CRecPos& end) const;

private:
    CFormattingProfile profile;
    const CMarker* parse;
    const CMarker* parseSource;
    const CMarkerSubSet* included;
    CFormattedRecord Read(CRecord& record, const CRecPos* begin, const CRecPos* end) const;
};

