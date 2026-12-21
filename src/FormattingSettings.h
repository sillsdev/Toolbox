#pragma once

#ifndef RC_INVOKED
#include "FormattingProfile.h"
#include <afxcmn.h>
class CDatabaseType;
class Str8;
class CDocxExport;
class FormattingDialog : public CDialog
{
    CDatabaseType& type;
    CFormattingProfile* exportSettings;
    int* exportWidth;
    const Str8* exportName;
    int selected = -1;
    bool loading = true;
    bool dirty = false;

    CFormattingProfile editing;
    CListCtrl* Tiers();
    int SelectedTier();
    void PopulateTiers();
    void ShowTiers(int index);
    void SelectTier();
    BOOL OnNotify(WPARAM w, LPARAM l, LRESULT* result) override;
    CComboBox* Combo(int id);
    void SetMeasure(int id, int twips, int scale);
    void Load(int index);
    void UpdateOptions();
    bool Invalid(int id, LPCTSTR message);
    bool Measure(int id, int scale, int& twips);
    BOOL OnInitDialog() override;
    BOOL OnCommand(WPARAM w, LPARAM l) override;
    void OnOK() override;

public:
    FormattingDialog(CDatabaseType& database, CWnd* parent, CFormattingProfile* settings = nullptr,
                     int* width = nullptr, const Str8* name = nullptr);
    bool SaveSettings();
};

// Edit a pending export process, or choose an existing process for formatted copy.
bool EditFormattingSettings(CDatabaseType& type, CWnd* parent, CFormattingProfile* settings = nullptr,
                            int* width = nullptr, const Str8* name = nullptr);
#endif

#define IDC_FMT_PROCESS 2100
#define IDC_FMT_REFPLACE 2110
#define IDC_FMT_QUOTES 2111
#define IDC_FMT_NUMBER 2115
#define IDC_FMT_PARENS 2116
#define IDC_FMT_ATTRIB 2117
#define IDC_FMT_MORPHS 2118
#define IDC_FMT_JOIN 2119
#define IDC_FMT_GAP 2120
#define IDC_FMT_EXTRA 2121
#define IDC_FMT_INDENT 2122
#define IDC_FMT_WIDTH 2123
#define IDC_FMT_INCLUDE_ALL 2108
#define IDC_FMT_EXCLUDE_ALL 2113
#define IDC_FMT_TIERS 2102
#define IDC_FMT_UP 2103
#define IDC_FMT_DOWN 2104
#define IDC_FMT_ROLE 2105
#define IDC_FMT_ITALIC 2109
#define IDC_FMT_ABOVE 2112
