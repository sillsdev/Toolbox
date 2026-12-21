#pragma once

#include "str8.h"
#include <vector>

class CDatabaseType;
class Object_istream;
class Object_ostream;
class Object_ofstream;

struct CFormattingProfile
{
    enum class Quotes { None, Single, Double };
    enum class PosOrder { Source, AboveGloss, BelowGloss };
    PosOrder posOrder = PosOrder::Source;
    enum class Reference { Above = 0, AfterTranslation = 2 };

    Str8 text = "tx", breakdown = "mb", gloss = "ge", partOfSpeech = "ps";
    Str8 reference = "ref", translation = "ft";
    Quotes quotes = Quotes::None;
    Reference referencePosition = Reference::Above;
    Str8 excludedMarkers;
    bool separateText = false;
    bool trailingAttribution = false;
    bool joinLines = false;
    bool hideText = false;
    bool hideBreakdown = false;
    bool hideGloss = false;
    bool hidePartOfSpeech = false;
    bool italicText = false;
    bool italicBreakdown = false;
    bool numberPlaceholder = false;
    bool parenthesizeReference = false;
    bool alignMorphemes = false;
    int wordGapTwips = 72;
    int extraLineTwips = 0;
    int indentTwips = 0;

    // Only output preferences belong here. The marker owns its language,
    // and the database's interlinear processes determine alignment.
    struct Tier
    {
        Str8 marker;
        bool included = true;
        bool italic = false;
        bool above = false;
    };
    std::vector<Tier> tiers;
    const Tier* FindTier(const Str8& marker) const;
    size_t TierRank(const Str8& marker) const;
    Tier DefaultTier(const Str8& marker) const;
    void InferDefaultRoles(CDatabaseType& type);

    static CFormattingProfile PaperExample();
    bool Read(Object_istream& input);
    void Write(Object_ostream& output) const;
    void Write(Object_ofstream& output) const;
};
