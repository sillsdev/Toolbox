#pragma once

#include <vector>

class CField;
class CMarker;
class CRecPos;
class CInterlinearProcList;

// Borrowed half-open ranges in Str8 offsets. Discard before editing the record.
struct CFieldSpan
{
    const CField* field;
    int begin;
    int end;
};

using CInterlinearTiers = std::vector<CFieldSpan>;

struct CInterlinearWord
{
    CInterlinearTiers tiers;
    std::vector<CInterlinearTiers> morphemes;
};

struct CInterlinearBundle
{
    const CField* first;
    const CField* last;
    std::vector<CInterlinearWord> words;
};

class CInterlinearBundleReader
{
public:
    static const CMarker* ParseMarker(CInterlinearProcList* processes,
                                      const CMarker** source = nullptr);
    // Start at the first field. On failure leave the result untouched.
    static bool TryRead(const CRecPos& start, const CMarker* parse, CInterlinearBundle& result);
    // Also used by XML for its historical last-tier pass without a parse.
    static std::vector<CInterlinearTiers> ReadColumns(CRecPos start, int limit);
};

