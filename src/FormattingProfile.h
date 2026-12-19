#pragma once

#include "str8.h"
#include <vector>

class Object_istream;
class Object_ostream;
class Object_ofstream;

struct CFormattingProfile
{
    enum class Quotes { None, Single, Double };
    enum class Reference { Above, Omit, AfterTranslation };

    Str8 name = "Complete text";
    Str8 text = "tx", breakdown = "mb", gloss = "ge", partOfSpeech = "ps";
    Str8 reference = "ref", translation = "ft";
    Quotes quotes = Quotes::None;
    Reference referencePosition = Reference::Above;
    Str8 excludedMarkers;
    bool separateText = false;
    bool trailingAttribution = false;
    bool joinLines = false;
    bool hideText = false;
    bool hidePartOfSpeech = false;
    bool italicText = false;
    bool italicBreakdown = false;
    bool numberPlaceholder = false;
    bool parenthesizeReference = false;
    bool alignMorphemes = false;
    int wordGapTwips = 72;
    int extraLineTwips = 0;
    int indentTwips = 0;

    static CFormattingProfile PaperExample();
};

// Presets are available without writing anything to existing database types.
class CFormattingProfiles
{
public:
    CFormattingProfile Get(const Str8& name) const;
    const std::vector<CFormattingProfile>& Custom() const { return custom; }
    bool Save(const CFormattingProfile& profile);
    const Str8& ClipboardName() const { return clipboardName; }
    int ClipboardWidth() const { return clipboardWidth; }
    bool SaveClipboard(const CFormattingProfile& profile, int width);
    bool Read(Object_istream& input);
    void Write(Object_ostream& output) const;
    void Write(Object_ofstream& output) const;

private:
    Str8 clipboardName = "Complete text";
    int clipboardWidth = 8640;
    std::vector<CFormattingProfile> custom;
};

