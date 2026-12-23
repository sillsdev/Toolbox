#pragma once

#include "RecordFormatter.h"

struct CClipboardContent
{
    std::string rtf; // Rich Text Format with named paragraph and character styles
    std::string html; // CF_HTML, including the byte-offset header
    std::wstring text; // Unicode plain text with Windows line endings

    bool Publish(HWND owner, UINT toolboxFormat, const Str8& original) const;
};

CClipboardContent FormatClipboard(const CFormattedRecord& record,
    const CFormattingProfile& profile, int widthTwips);
