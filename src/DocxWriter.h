#pragma once

#include "RecordFormatter.h"
#include <string>
#include <map>
#include <set>

struct CDocxStyles
{
    std::map<std::string, std::string> ids;
    std::set<std::string> names;
    std::string xml;
};

// Consume each borrowed record before its database changes. Write to a fresh
// stream in a COM-initialized apartment and discard the stream on failure.
class CDocxWriter
{
    CDocxStyles styles;
    std::string body;
public:
    void Append(const CFormattedRecord& record, const CFormattingProfile& profile, int widthTwips = 9360);
    void AppendAlphabeticDivider(const Str8& heading, const CMarker* marker);
    HRESULT Write(IStream* destination) const;
};

