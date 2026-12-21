#include "stdafx.h"
#include "toolbox.h"
#include "InterlinearStructure.h"
#include "crecpos.h"
#include "interlin.h"

const CMarker* CInterlinearBundleReader::ParseMarker(CInterlinearProcList* processes,
                                                     const CMarker** source)
{
    if (source) *source = nullptr;
    if (processes)
        for (auto p = processes->pintprcFirst(); p; p = processes->pintprcNext(p))
            if (p->bParseProc())
            {
                if (source) *source = p->pmkrFrom();
                return p->pmkrTo();
            }
    return nullptr;
}

static CFieldSpan Span(const CRecPos& pos, const CRecPos& begin, const CRecPos& end)
{
    // The final column includes any longer tails on the lower tiers.
    int length = pos.pfld->GetLength();
    int stop = end.bEndOfField() ? length : __min(length, pos.iChar + (end.iChar - begin.iChar));
    return {pos.pfld, pos.iChar, stop};
}

std::vector<CInterlinearTiers> CInterlinearBundleReader::ReadColumns(CRecPos start, int limit)
{
    std::vector<CInterlinearTiers> columns;
    while (start.iChar < limit && !start.bEndOfField())
    {
        CRecPos end = start;
        ++end.iChar;
        while (!end.bEndOfField() && !end.bAtWdBegInBundle())
            ++end.iChar;

        columns.emplace_back();
        for (CRecPos tier = start; ; tier.NextField())
        {
            columns.back().push_back(Span(tier, start, end));
            if (tier.bLastInBundle())
                break;
        }
        start.iChar = end.iChar;
    }
    return columns;
}

bool CInterlinearBundleReader::TryRead(const CRecPos& start, const CMarker* parse,
                                      CInterlinearBundle& result)
{
    if (!start.pfld || start.iChar != 0 || !start.bFirstInterlinear() || !start.bInterlinear())
        return false;

    result.first = start.pfld;
    result.last = start.rpsEndOfBundle().pfld;
    result.words.clear();
    for (CRecPos word = start; !word.bEndOfField(); )
    {
        CRecPos end = word.rpsNextWdBeginBundle();
        result.words.emplace_back();
        auto& item = result.words.back();
        for (CRecPos tier = word; ; tier.NextField())
        {
            if (tier.pfld->pmkr() == parse)
            {
                int limit = end.bEndOfField() ? tier.pfld->GetLength() : end.iChar;
                item.morphemes = ReadColumns(tier, limit);
                break;
            }
            item.tiers.push_back(Span(tier, word, end));
            if (tier.bLastInBundle())
                break;
        }
        word.iChar = end.iChar;
    }
    return true;
}

