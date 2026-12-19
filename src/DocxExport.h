#pragma once

#define IDD_DOCX_EXPORT 498
#define IDC_DOCX_FORMAT 2130
#define IDC_DOCX_PROFILE 2131
#define IDC_DOCX_EDIT 2132
#define IDC_DOCX_WIDTH 2133
#define IDC_DOCX_NAME 2134

#ifndef RC_INVOKED
#include "export.h"

class CDocxExport : public CExportProcess
{
    Str8 profile = "Complete text";
    Str8 path;
    int width = 9360;
    bool Edit(bool rename);
public:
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
    BOOL bCanAutoOpen() const override { return FALSE; }
    BOOL bModify() override { return Edit(true); }
    BOOL bCopy(CSetEl** result) override { return Add(m_pexpsetMyOwner, result, this); }
    BOOL bExport(CIndex* index, const CRecLookEl* current, const Str8& database, Str8& message) override;
    bool Save(CIndex* index, const CRecLookEl* current, Scope scope,
              const wchar_t* database, const wchar_t* destination) const;
};
#endif
