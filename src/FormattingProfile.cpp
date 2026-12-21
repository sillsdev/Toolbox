#include "stdafx.h"
#include "toolbox.h"
#include "FormattingProfile.h"
#include "obstream.h"
#include "typ.h"
#include "interlin.h"
#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <iterator>
#include <string>

size_t CFormattingProfile::TierRank(const Str8& marker) const
{
    for (size_t i = 0; i < tiers.size(); ++i)
        if (tiers[i].marker == marker) return i;
    return tiers.size();
}

const CFormattingProfile::Tier* CFormattingProfile::FindTier(const Str8& marker) const
{
    auto rank = TierRank(marker);
    return rank < tiers.size() ? &tiers[rank] : nullptr;
}

CFormattingProfile::Tier CFormattingProfile::DefaultTier(const Str8& marker) const
{
    if (marker == text) return {marker, !hideText, italicText, separateText};
    if (marker == breakdown) return {marker, !hideBreakdown, italicBreakdown};
    if (marker == gloss) return {marker, !hideGloss};
    if (marker == partOfSpeech) return {marker, !hidePartOfSpeech};
    return {marker};
}

namespace {
std::string RoleKey(const Str8& value)
{
    std::string key;
    for (unsigned char ch : std::string(value))
        if (std::isalnum(ch))
            key += static_cast<char>(std::tolower(ch));
    return key;
}
}

void CFormattingProfile::InferDefaultRoles(CDatabaseType& type)
{
    std::vector<const CMarker*> markers;
    const CMarker* parseSource = nullptr;
    const CMarker* parseTarget = nullptr;
    auto add = [&](const CMarker* marker) {
        if (marker && std::find(markers.begin(), markers.end(), marker) == markers.end())
            markers.push_back(marker);
    };
    auto processes = type.pintprclst();
    if (processes)
        for (auto proc = processes->pintprcFirst(); proc; proc = processes->pintprcNext(proc))
        {
            add(proc->pmkrFrom());
            add(proc->pmkrTo());
            if (proc->bParseProc() && !parseTarget)
            {
                parseSource = proc->pmkrFrom();
                parseTarget = proc->pmkrTo();
            }
        }
    auto markerSet = type.pmkrset();
    for (auto marker = markerSet->pmkrFirst(); marker; marker = markerSet->pmkrNext(marker))
        if (marker->bInterlinear()) add(marker);

    using RoleMember = Str8 CFormattingProfile::*;
    const RoleMember roleMembers[] = {&CFormattingProfile::text, &CFormattingProfile::breakdown,
        &CFormattingProfile::gloss, &CFormattingProfile::partOfSpeech,
        &CFormattingProfile::reference, &CFormattingProfile::translation};

    auto infer = [&](RoleMember role, const char* conventional, const CMarker* preferred,
                     std::initializer_list<const char*> fieldNames,
                     std::initializer_list<const char*> markerNames) {
        auto& current = this->*role;
        // A blank role is an explicit choice of Other. Preserve custom assignments
        // and conventional markers that actually occur among the eligible fields.
        if (current != conventional || std::any_of(markers.begin(), markers.end(),
            [&](const CMarker* marker) { return current == marker->sMarker(); }))
            return;
        auto available = [&](const CMarker* marker) {
            return marker && std::find(markers.begin(), markers.end(), marker) != markers.end() &&
                std::none_of(std::begin(roleMembers), std::end(roleMembers),
                [&](RoleMember other) { return other != role && this->*other == marker->sMarker(); });
        };
        if (available(preferred))
        {
            current = preferred->sMarker();
            return;
        }
        for (auto name : fieldNames)
            for (auto marker : markers)
                if (available(marker) && RoleKey(marker->sFieldName()) == name)
                {
                    current = marker->sMarker();
                    return;
                }
        for (auto name : markerNames)
            for (auto marker : markers)
                if (available(marker) && RoleKey(marker->sMarker()) == name)
                {
                    current = marker->sMarker();
                    return;
                }
    };

    infer(&CFormattingProfile::breakdown, "mb", parseTarget,
        {"morphemebreaks", "morphemes", "morphemebreakdown", "morphs", "segmentation", "morphologicalanalysis"},
        {"mb", "morph", "morphs", "morpheme", "morphemes", "seg"});
    infer(&CFormattingProfile::text, "tx", parseSource,
        {"text", "originaltext", "vernaculartext", "vernacular", "surfacetext", "words"},
        {"tx", "txt", "text", "vernacular"});
    infer(&CFormattingProfile::gloss, "ge", nullptr,
        {"morphemegloss", "morphemeglosses", "gloss", "glosses", "englishgloss", "wordgloss", "wordglosses"},
        {"ge", "gl", "gloss", "mg", "mge", "wg", "wge"});
    infer(&CFormattingProfile::partOfSpeech, "ps", nullptr,
        {"partofspeech", "partsofspeech", "pos", "grammaticalcategory", "grammaticalcategories", "wordclass"},
        {"ps", "pos"});

    // Reference and free translation are ordinary fields alongside the example.
    const auto interlinear = markers;
    markers.clear();
    for (auto marker = markerSet->pmkrFirst(); marker; marker = markerSet->pmkrNext(marker))
        if (std::find(interlinear.begin(), interlinear.end(), marker) == interlinear.end())
            add(marker);
    const CMarker* referenceMarker = type.pmkrRef();
    if (!referenceMarker && type.bTextFile())
        referenceMarker = type.pmkrTextRef();
    infer(&CFormattingProfile::reference, "ref", referenceMarker,
        {"reference", "textreference", "examplereference", "sentencereference"},
        {"ref", "rf", "reference"});
    infer(&CFormattingProfile::translation, "ft", nullptr,
        {"freetranslation", "freetranslations", "translation", "englishtranslation"},
        {"ft", "tr", "trans", "translation"});
}

CFormattingProfile CFormattingProfile::PaperExample()
{
    CFormattingProfile profile;
    profile.quotes = Quotes::Single;
    profile.excludedMarkers = profile.reference;
    profile.hideText = profile.hidePartOfSpeech = true;
    profile.italicBreakdown = profile.numberPlaceholder = true;
    profile.indentTwips = 432;
    return profile;
}

namespace {
const char* const section = "formatting";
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
    {"hideBreakdown", &CFormattingProfile::hideBreakdown},
    {"hideGloss", &CFormattingProfile::hideGloss},
    {"hideText", &CFormattingProfile::hideText}, {"hidePos", &CFormattingProfile::hidePartOfSpeech},
    {"italicText", &CFormattingProfile::italicText}, {"italicBreakdown", &CFormattingProfile::italicBreakdown},
    {"numberPlaceholder", &CFormattingProfile::numberPlaceholder},
    {"parenthesizeReference", &CFormattingProfile::parenthesizeReference},
    {"alignMorphemes", &CFormattingProfile::alignMorphemes}
};


template<class Stream>
void WriteOptions(Stream& output, const CFormattingProfile& p)
{
    output.WriteBeginMarker(section);
    for (const auto& role : roles)
        output.WriteString(role.key, p.*role.member);
    for (const auto& flag : flags)
        output.WriteBool(flag.key, p.*flag.member);
    for (const auto& tier : p.tiers)
    {
        output.WriteBeginMarker("tier", tier.marker);
        output.WriteBool("omit", !tier.included);
        output.WriteBool("italic", tier.italic);
        output.WriteBool("above", tier.above);
        output.WriteEndMarker("tier");
    }
    output.WriteInteger("posOrder", static_cast<int>(p.posOrder));
    output.WriteInteger("quotes", static_cast<int>(p.quotes));
    output.WriteInteger("referencePosition", static_cast<int>(p.referencePosition));
    output.WriteInteger("wordGapTwips", p.wordGapTwips);
    output.WriteInteger("extraLineTwips", p.extraLineTwips);
    output.WriteInteger("indentTwips", p.indentTwips);
    output.WriteEndMarker(section);
}
} // namespace

void CFormattingProfile::Write(Object_ostream& output) const { WriteOptions(output, *this); }
void CFormattingProfile::Write(Object_ofstream& output) const { WriteOptions(output, *this); }

bool CFormattingProfile::Read(Object_istream& input)
{
    CFormattingProfile p;
    if (!input.bReadBeginMarker(section))
        return false;
    // Empty roles are deliberately unassigned. WriteString omits empty values.
    for (const auto& role : roles)
        (p.*role.member).Empty();
    int quotes = 0, position = 0, posOrder = 0;
    while (!input.bAtEnd())
    {
        Str8 marker;
        if (input.bReadBeginMarker("tier", marker))
        {
            BOOL omit = FALSE, italic = FALSE, above = FALSE;
            while (!input.bAtEnd())
            {
                if (input.bReadBool("omit", omit) || input.bReadBool("italic", italic) ||
                    input.bReadBool("above", above)) continue;
                if (input.bEnd("tier")) break;
            }
            if (!marker.IsEmpty() && !p.FindTier(marker))
                p.tiers.push_back({marker, !omit, italic != FALSE, above != FALSE});
            continue;
        }
        if (input.bReadInteger("posOrder", posOrder) ||
            input.bReadInteger("quotes", quotes) || input.bReadInteger("referencePosition", position) ||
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
    if (posOrder >= 0 && posOrder <= 2)
        p.posOrder = static_cast<CFormattingProfile::PosOrder>(posOrder);
    if (quotes >= 0 && quotes <= 2)
        p.quotes = static_cast<CFormattingProfile::Quotes>(quotes);
    if (position == static_cast<int>(CFormattingProfile::Reference::AfterTranslation))
        p.referencePosition = CFormattingProfile::Reference::AfterTranslation;
    *this = p;
    return true;
}

