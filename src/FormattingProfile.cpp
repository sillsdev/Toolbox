#include "stdafx.h"
#include "toolbox.h"
#include "FormattingProfile.h"
#include "obstream.h"

CFormattingProfile CFormattingProfile::PaperExample()
{
    CFormattingProfile profile;
    profile.name = "Paper example";
    profile.quotes = Quotes::Single;
    profile.referencePosition = Reference::Omit;
    profile.hideText = profile.hidePartOfSpeech = true;
    profile.italicBreakdown = profile.numberPlaceholder = true;
    profile.indentTwips = 432;
    return profile;
}

CFormattingProfile CFormattingProfiles::Get(const Str8& name) const
{
    for (const auto& profile : custom)
        if (profile.name == name)
            return profile;
    auto paper = CFormattingProfile::PaperExample();
    return name == paper.name ? paper : CFormattingProfile{};
}

namespace {
const char* const section = "formattedOutputProfile";
struct Role { const char* key; Str8 CFormattingProfile::*member; };
const Role roles[] = {
    {"excludedMarkers", &CFormattingProfile::excludedMarkers},
    {"text", &CFormattingProfile::text}, {"breakdown", &CFormattingProfile::breakdown},
    {"gloss", &CFormattingProfile::gloss}, {"pos", &CFormattingProfile::partOfSpeech},
    {"reference", &CFormattingProfile::reference}, {"translation", &CFormattingProfile::translation}
};
struct Flag { const char* key; bool CFormattingProfile::*member; };
const Flag flags[] = {
    {"separateText", &CFormattingProfile::separateText},
    {"trailingAttribution", &CFormattingProfile::trailingAttribution},
    {"joinLines", &CFormattingProfile::joinLines},
    {"hideText", &CFormattingProfile::hideText}, {"hidePos", &CFormattingProfile::hidePartOfSpeech},
    {"italicText", &CFormattingProfile::italicText}, {"italicBreakdown", &CFormattingProfile::italicBreakdown},
    {"numberPlaceholder", &CFormattingProfile::numberPlaceholder},
    {"parenthesizeReference", &CFormattingProfile::parenthesizeReference},
    {"alignMorphemes", &CFormattingProfile::alignMorphemes}
};

}

bool CFormattingProfiles::Save(const CFormattingProfile& profile)
{
    if (profile.name.IsEmpty() || profile.name.Find('\n') >= 0 || profile.name.Find('\r') >= 0 ||
        profile.wordGapTwips < 0 || profile.extraLineTwips < 0 || profile.indentTwips < 0)
        return false;
    for (const auto& role : roles)
    {
        const auto& marker = profile.*role.member;
        if (marker.Find('\n') >= 0 || marker.Find('\r') >= 0)
            return false;
    }
    for (auto& entry : custom)
        if (entry.name == profile.name)
        {
            entry = profile;
            return true;
        }
    custom.push_back(profile);
    return true;
}

bool CFormattingProfiles::SaveClipboard(const CFormattingProfile& profile, int width)
{
    if (width <= 0 || !Save(profile))
        return false;
    clipboardName = profile.name;
    clipboardWidth = width;
    return true;
}

namespace {
template<class Stream>
void WriteProfiles(Stream& output, const CFormattingProfiles& settings)
{
    if (settings.ClipboardName() != "Complete text")
        output.WriteString("formattedClipboard", settings.ClipboardName());
    if (settings.ClipboardWidth() != 8640)
        output.WriteInteger("formattedClipboardWidth", settings.ClipboardWidth());
    for (const auto& p : settings.Custom())
    {
        output.WriteBeginMarker(section, p.name);
        for (const auto& role : roles)
            output.WriteString(role.key, p.*role.member);
        for (const auto& flag : flags)
            output.WriteBool(flag.key, p.*flag.member);
        output.WriteInteger("quotes", static_cast<int>(p.quotes));
        output.WriteInteger("referencePosition", static_cast<int>(p.referencePosition));
        output.WriteInteger("wordGapTwips", p.wordGapTwips);
        output.WriteInteger("extraLineTwips", p.extraLineTwips);
        output.WriteInteger("indentTwips", p.indentTwips);
        output.WriteEndMarker(section);
    }
}
}

void CFormattingProfiles::Write(Object_ostream& output) const { WriteProfiles(output, *this); }
void CFormattingProfiles::Write(Object_ofstream& output) const { WriteProfiles(output, *this); }

bool CFormattingProfiles::Read(Object_istream& input)
{
    if (input.bReadString("formattedClipboard", clipboardName))
        return true;
    if (input.bReadInteger("formattedClipboardWidth", clipboardWidth))
    {
        if (clipboardWidth <= 0) clipboardWidth = 8640;
        return true;
    }
    CFormattingProfile p;
    if (!input.bReadBeginMarker(section, p.name))
        return false;
    // Empty roles are deliberately unassigned. WriteString omits empty values.
    for (const auto& role : roles)
        (p.*role.member).Empty();
    int quotes = 0, position = 0;
    while (!input.bAtEnd())
    {
        if (input.bReadInteger("quotes", quotes) || input.bReadInteger("referencePosition", position) ||
            input.bReadInteger("wordGapTwips", p.wordGapTwips) ||
            input.bReadInteger("extraLineTwips", p.extraLineTwips) ||
            input.bReadInteger("indentTwips", p.indentTwips))
            continue;
        bool matched = false;
        for (const auto& role : roles)
            if (input.bReadString(role.key, p.*role.member))
            {
                matched = true;
                break;
            }
        if (matched) continue;
        for (const auto& flag : flags)
        {
            BOOL enabled = FALSE;
            if (input.bReadBool(flag.key, enabled))
            {
                p.*flag.member = enabled != FALSE;
                matched = true;
                break;
            }
        }
        if (!matched && input.bEnd(section))
            break;
    }
    if (quotes >= 0 && quotes <= 2)
        p.quotes = static_cast<CFormattingProfile::Quotes>(quotes);
    if (position >= 0 && position <= 2)
        p.referencePosition = static_cast<CFormattingProfile::Reference>(position);
    Save(p);
    return true;
}

