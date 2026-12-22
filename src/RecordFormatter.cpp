#include "stdafx.h"
#include "toolbox.h"
#include "RecordFormatter.h"
#include "crecpos.h"
#include <unordered_map>
#include <algorithm>

namespace {
using Profile = CFormattingProfile;

bool HasRole(const CFormattedField& field, const Str8& role)
{
    return !role.IsEmpty() && field.source.field->pmkr()->sMarker() == role;
}

ExampleRole TierRole(const CFormattedField& field, const Profile& profile)
{
    if (HasRole(field, profile.text)) return ExampleRole::Text;
    if (HasRole(field, profile.breakdown)) return ExampleRole::Breakdown;
    if (HasRole(field, profile.gloss)) return ExampleRole::Gloss;
    if (HasRole(field, profile.partOfSpeech)) return ExampleRole::PartOfSpeech;
    return ExampleRole::None;
}

bool Excluded(const CField* field, const std::string& names)
{
    return names.size() > 2 && names.find(" " + std::string(field->pmkr()->sMarker()) + " ") != std::string::npos;
}

// Only cross ordinary fields the profile explicitly excludes. Other gaps
// (including hidden examples and repeated references) are ambiguous.
bool LeadsInto(CRecord& record, const CField* ref, const CField* first,
               const Profile& profile, const std::string& excluded)
{
    for (auto f = record.pfldNext(ref); f; f = record.pfldNext(f))
    {
        if (f == first) return true;
        auto marker = f->pmkr();
        if (!Excluded(f, excluded) || marker->bInterlinear() ||
            marker->sMarker() == profile.reference || marker->sMarker() == profile.translation)
            break;
    }
    return false;
}

void QuoteTranslation(CFormattedField& field, Profile::Quotes quotes, bool attribution)
{
    if (quotes == Profile::Quotes::None || !field.IsComplete())
        return;
    std::string text;
    for (const auto& run : field.runs)
    {
        const char* data = run.source.field->sContents();
        text.append(data + run.source.begin, run.source.end - run.source.begin);
    }
    auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return;
    // The user opts into the "final (source)" convention. Otherwise every
    // parenthesis remains part of the translation.
    const auto last = text.find_last_not_of(" \t\r\n");
    size_t closeAt = last + 1;
    if (attribution && text[last] == ')')
    {
        int depth = 1;
        for (size_t i = last; i > first; )
        {
            const char ch = text[--i];
            if (ch == ')') ++depth;
            if (ch == '(' && --depth == 0)
            {
                if (i > first && (text[i - 1] == ' ' || text[i - 1] == '\t'))
                    closeAt = text.find_last_not_of(" \t", i - 1) + 1;
                break;
            }
        }
    }
    text = text.substr(first, closeAt - first);
    const bool single = quotes == Profile::Quotes::Single;
    const std::string open = single ? u8"\u2018" : u8"\u201c";
    const std::string close = single ? u8"\u2019" : u8"\u201d";
    const char straight = single ? '\'' : '"';
    if ((text.size() >= 2 && text.front() == straight && text.back() == straight) ||
        (text.size() >= open.size() + close.size() && text.compare(0, open.size(), open) == 0 &&
         text.compare(text.size() - close.size(), close.size(), close) == 0))
        return;
    field.prefix = open;
    field.suffix = close;
    field.suffixOffset = closeAt;
}

// Keep source boundaries even when the top or bottom tier is hidden.
struct BundleLocation
{
    size_t block;
    const CField* first;
    const CField* last;
};

void DecorateExamples(CRecord& record, CFormattedRecord& blocks,
                      const std::vector<BundleLocation>& bundles, const Profile& profile,
                      const std::string& excluded)
{
    // Work backwards so removing a reference cannot invalidate earlier indices.
    size_t count = bundles.size();
    while (count)
    {
        const auto& last = bundles[--count];
        while (count && bundles[count - 1].block + 1 == bundles[count].block &&
               record.pfldNext(bundles[count - 1].last) == bundles[count].first)
            --count;
        const auto& first = bundles[count];
        for (size_t i = count; i < bundles.size() && bundles[i].block <= last.block; ++i)
        {
            auto& words = std::get<CFormattedBundle>(blocks[bundles[i].block]);
            if (!words.empty())
            {
                words.front().numberPlaceholder = profile.numberPlaceholder;
                break;
            }
        }
        const CField* previous = last.last;
        size_t after = last.block + 1;
        for (; after < blocks.size(); ++after)
        {
            auto field = std::get_if<CFormattedField>(&blocks[after]);
            if (!field || record.pfldNext(previous) != field->source.field ||
                !HasRole(*field, profile.translation) || !field->IsComplete())
                break;
            QuoteTranslation(*field, profile.quotes, profile.trailingAttribution);
            field->role = ExampleRole::Translation;
            previous = field->source.field;
        }
        if (!first.block)
            continue;
        auto position = blocks.begin() + first.block - 1;
        auto ref = std::get_if<CFormattedField>(&*position);
        if (!ref || !ref->IsComplete() || !HasRole(*ref, profile.reference) ||
            !LeadsInto(record, ref->source.field, first.first, profile, excluded))
            continue;
        ref->role = ExampleRole::Reference;
        if (profile.parenthesizeReference)
        {
            ref->prefix = "(";
            ref->suffix = ")";
        }
        if (profile.referencePosition == Profile::Reference::AfterTranslation && after > last.block + 1)
        {
            ref->inlineReference = true;
            std::rotate(position, position + 1, blocks.begin() + after);
        }
    }
}
}


namespace {
// Parse each selected field once. A style can start in one word and end in another.
struct TierCursor
{
    const CFormattedField* field;
    int offset = 0;
    size_t run = 0;

    bool Append(CFieldSpan span, CFormattedTiers& cells)
    {
        // Reject gaps or overlaps instead of silently losing or duplicating text.
        if (span.begin != offset || span.end < span.begin || span.end > field->source.end)
            return false;
        offset = span.end;
        CFormattedField cell{span, {}};
        cell.italic = field->italic;
        cell.role = field->role;
        cell.normalizeSpacing = true;
        while (run < field->runs.size())
        {
            auto part = field->runs[run];
            if (part.source.begin >= span.end)
                break;
            part.source.begin = __max(part.source.begin, span.begin);
            part.source.end = __min(part.source.end, span.end);
            if (part.source.begin < part.source.end)
                cell.runs.push_back(part);
            if (field->runs[run].source.end > span.end)
                break;
            ++run;
        }
        cells.push_back(std::move(cell));
        return true;
    }
};

// XML uses the original physical offsets. Formatted output also accepts tiers
// wrapped at different byte positions, provided each tier has the same lines.
bool ReadLines(CRecord& record, CField* first, const CMarker* parse, CInterlinearBundle& bundle,
               std::vector<size_t>& breaks)
{
    if (first->sContents().Find('\n') < 0)
    {
        for (auto f = first; f != bundle.last; )
        {
            f = record.pfldNext(f);
            if (f->sContents().Find('\n') >= 0 && f->sContents().Find('\n') + 1 < (int)f->GetLength())
                return false;
        }
        return true;
    }
    struct Tier
    {
        CField* original;
        std::vector<int> starts{0};
    };
    std::vector<Tier> tiers;
    for (auto field = first; field; field = record.pfldNext(field))
    {
        Tier tier{field};
        const char* text = field->sContents();
        for (int i = 0; i + 1 < (int)field->GetLength(); ++i)
            if (text[i] == '\n') tier.starts.push_back(i + 1);
        if (!tiers.empty() && tiers.front().starts.size() != tier.starts.size())
            return false;
        tiers.push_back(std::move(tier));
        if (field == bundle.last) break;
    }
    if (tiers.front().starts.size() == 1)
        return true;

    bundle.words.clear();
    for (size_t line = 0; line < tiers.front().starts.size(); ++line)
    {
        auto slice = [&](const Tier& tier) {
            int begin = tier.starts[line];
            int end = line + 1 < tier.starts.size() ? tier.starts[line + 1] : tier.original->GetLength();
            return new CField(tier.original->pmkr(), tier.original->sContents().Mid(begin, end - begin));
        };
        CRecord row(slice(tiers.front()));
        std::unordered_map<const CField*, const Tier*> sources;
        sources.emplace(row.pfldFirst(), &tiers.front());
        for (size_t i = 1; i < tiers.size(); ++i)
        {
            auto part = slice(tiers[i]);
            row.Add(part);
            sources.emplace(part, &tiers[i]);
        }
        CInterlinearBundle parsed;
        if (!CInterlinearBundleReader::TryRead(CRecPos(0, row.pfldFirst(), &row), parse, parsed) ||
            parsed.words.empty())
            return false;
        auto restore = [&](CInterlinearTiers& spans) {
            for (auto& span : spans)
            {
                const auto& tier = *sources.at(span.field);
                span.field = tier.original;
                span.begin += tier.starts[line];
                span.end += tier.starts[line];
            }
        };
        if (line) breaks.push_back(bundle.words.size());
        for (auto& word : parsed.words)
        {
            restore(word.tiers);
            for (auto& morph : word.morphemes) restore(morph);
            bundle.words.push_back(std::move(word));
        }
    }
    return true;
}

CFormattedBundle Align(const CInterlinearBundle& bundle, const CFormattedTiers& fields,
                       const Profile& profile, const CMarker* morphemeSource)
{
    std::unordered_map<const CField*, TierCursor> visible;
    CFormattedTiers above;
    for (const auto& field : fields)
    {
        if (!field.IsComplete())
            return {};
        const auto tier = profile.FindTier(field.source.field->pmkr()->sMarker());
        if (tier ? tier->above : profile.separateText && HasRole(field, profile.text))
        {
            above.push_back(field);
            above.back().normalizeSpacing = true;
        }
        else
            visible.emplace(field.source.field, TierCursor{&field});
    }
    if (visible.empty() && above.empty()) return {};
    auto append = [&](const CInterlinearTiers& spans, CFormattedTiers& cells) {
        for (const auto& span : spans)
        {
            auto tier = visible.find(span.field);
            if (tier != visible.end() && !tier->second.Append(span, cells))
                return false;
        }
        return true;
    };

    CFormattedBundle result;
    for (const auto& word : bundle.words)
    {
        auto& output = result.emplace_back();
        output.morphemeSource = morphemeSource;
        if (!append(word.tiers, output.tiers))
            return {};
        // Keep the original spans for selection and XML. In a merged word,
        // separate otherwise adjacent labels without doubling affix boundaries.
        std::unordered_map<const CField*, char> endings;
        for (const auto& morph : word.morphemes)
        {
            CFormattedTiers cells;
            if (!append(morph, cells))
                return {};
            if (!profile.alignMorphemes && word.morphemes.size() > 1)
                for (auto& cell : cells)
                {
                    auto runs = cell.DisplayRuns();
                    if (runs.empty()) continue;
                    auto& previous = endings[cell.source.field];
                    char first = runs.front().text.front();
                    if (previous && previous != '-' && previous != '=' && first != '-' && first != '=')
                        cell.prefix = "-";
                    previous = runs.back().text.back();
                }
            if (!cells.empty())
                output.morphemes.push_back(std::move(cells));
        }
    }
    for (const auto& tier : visible)
        if (tier.second.offset != tier.second.field->source.end)
            return {};
    if (!result.empty()) result.front().above = std::move(above);
    return result;
}
}

CRecordFormatter::CRecordFormatter(CInterlinearProcList* processes, const CMarkerSubSet* included,
                                   const CFormattingProfile& settings)
    : profile(settings), included(included)
{
    parse = CInterlinearBundleReader::ParseMarker(processes, &parseSource);
}

CFormattedRecord CRecordFormatter::Format(CRecord& record) const
{
    return Read(record, nullptr, nullptr);
}

CFormattedRecord CRecordFormatter::FormatSelection(const CRecPos& begin, const CRecPos& end) const
{
    if (!begin.prec || begin.prec != end.prec || !begin.pfld || !end.pfld ||
        begin.iChar < 0 || end.iChar < 0 || begin.iChar > (int)begin.pfld->GetLength() ||
        end.iChar > (int)end.pfld->GetLength() || !(begin < end))
        return {};
    return Read(*begin.prec, &begin, &end);
}

CFormattedRecord CRecordFormatter::Read(CRecord& record, const CRecPos* begin, const CRecPos* end) const
{
    CFormattedRecord result;
    std::vector<BundleLocation> bundles;
    const std::string excluded = " " + std::string(profile.excludedMarkers) + " ";
    bool selecting = !begin;
    // Only the enclosing bundle can supply context before the selection.
    auto first = begin ? begin->rpsFirstInBundle().pfld : record.pfldFirst();
    auto breakdown = parse;
    // Without a parse process, separate columns can use the configured
    // morpheme breaks field as their source of boundaries and direction.
    if (!breakdown && profile.alignMorphemes && first && !profile.breakdown.IsEmpty())
        if (auto markers = first->pmkr()->pmkrsetMyOwner())
            breakdown = markers->pmkrSearch(profile.breakdown);
    const auto morphemeSource = parseSource && parseSource->plng() ? parseSource : breakdown;
    for (auto field = first; field; )
    {
        auto startField = field;
        CInterlinearBundle bundle;
        bool aligned = CInterlinearBundleReader::TryRead(CRecPos(0, field, &record), breakdown, bundle);
        const auto last = aligned ? bundle.last : field;
        CFormattedTiers fields;
        bool finished = false;
        bool hiddenTier = false;
        for (;;)
        {
            if (begin && field == begin->pfld)
                selecting = true;
            finished = end && field == end->pfld;
            if (selecting && (!included || included->bIncludes(field->pmkr())) &&
                !Excluded(field, excluded))
            {
                const int length = field->GetLength();
                int left = begin && field == begin->pfld ? begin->iChar : 0;
                int right = finished ? end->iChar : length;
                if (left < right || (!length && !finished))
                {
                    auto styled = FormatField({field, left, right});
                    const bool tier = aligned && styled.IsComplete();
                    if (tier) styled.role = TierRole(styled, profile);
                    const auto& marker = field->pmkr()->sMarker();
                    const auto saved = tier ? profile.FindTier(marker) : nullptr;
                    const auto options = saved ? *saved : profile.DefaultTier(marker);
                    const bool hidden = tier && !options.included;
                    hiddenTier |= hidden;
                    if (!hidden)
                    {
                        styled.italic = tier && options.italic;
                        fields.push_back(std::move(styled));
                    }
                }
            }
            if (finished || field == last)
                break;
            field = record.pfldNext(field);
        }

        // Reorder only the displayed fields. Parse spans still refer to
        // the original bundle, even if its first tier is hidden or moved.
        if (aligned && !profile.tiers.empty())
            std::stable_sort(fields.begin(), fields.end(), [&](const auto& a, const auto& b) {
                return profile.TierRank(a.source.field->pmkr()->sMarker()) <
                       profile.TierRank(b.source.field->pmkr()->sMarker());
            });
        CFormattedBundle table;
        std::vector<size_t> breaks;
        if (aligned && !fields.empty() && ReadLines(record, startField, breakdown, bundle, breaks))
            table = Align(bundle, fields, profile, morphemeSource);
        // Even an entirely hidden example anchors its reference and translations.
        if (fields.empty() && hiddenTier)
        {
            bundles.push_back({result.size(), bundle.first, bundle.last});
            result.emplace_back(CFormattedBundle{});
        }
        else if (!table.empty())
        {
            if (!profile.joinLines)
                for (size_t index : breaks) table[index].breakBefore = true;
            bundles.push_back({result.size(), bundle.first, bundle.last});
            result.emplace_back(std::move(table));
        }
        else
            for (auto& styled : fields)
                result.emplace_back(std::move(styled));

        if (finished)
            break;
        field = record.pfldNext(last);
    }
    DecorateExamples(record, result, bundles, profile, excluded);
    result.erase(std::remove_if(result.begin(), result.end(), [](const CFormattedBlock& block) {
        auto words = std::get_if<CFormattedBundle>(&block);
        return words && words->empty();
    }), result.end());
    return result;
}

