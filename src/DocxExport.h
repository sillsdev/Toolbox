#pragma once

#define IDD_DOCX_EXPORT 498
#define IDC_DOCX_FORMAT 2130
#define IDC_DOCX_EDIT 2132

#ifndef RC_INVOKED
#include "export.h"
#include "FormattingProfile.h"

class CDocxExport : public CExportProcess
{
    CFormattingProfile settings;
    bool clipboard = false;
    Str8 path;
    Str8 changeTablePath;
    int width = 9360;
    bool Edit(bool rename);
public:
    const CFormattingProfile& Settings() const { return settings; }
    int Width() const { return width; }
    bool IsClipboard() const { return clipboard; }
    void SetSettings(const CFormattingProfile& value, int widthTwips);
    void SelectForClipboard();
    static CDocxExport* ClipboardProcess(CExportProcessSet& owner);
    enum class Scope { Record, Window, Database };
    CDocxExport(const char* name, CExportProcessSet* owner);
    static BOOL Add(CExportProcessSet* owner, CSetEl** result, const CDocxExport* source = nullptr);
    static bool Read(Object_istream& input, CExportProcessSet* owner, CExportProcess** result);
#ifdef typWritefstream
    void WriteProperties(Object_ofstream& output) const override;
#else
    void WriteProperties(Object_ostream& output) const override;
#endif
    const char* pszType() const override { return "DOCX"; }
    BOOL bMDF(CFilter**) const override { return FALSE; }
    BOOL bCanAutoOpen() const override { return TRUE; }
    void WritePaths(std::ofstream& output) override;
    BOOL bModify() override { return Edit(true); }
    BOOL bCopy(CSetEl** result) override { return Add(m_pexpsetMyOwner, result, this); }
    BOOL bExport(CIndex* index, const CRecLookEl* current, const Str8& database, Str8& message) override;
    bool Save(CIndex* index, const CRecLookEl* current, Scope scope,
              const wchar_t* database, const wchar_t* destination, Str8* error = nullptr) const;
};
#endif
