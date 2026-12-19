#pragma once

#ifndef RC_INVOKED
class CDatabaseType;
class Str8;
class FormattingDialog : public CDialog
{
    CDatabaseType& type;
    Str8* exportName;
    int selected = -1;
    bool loading = true;
    bool dirty = false;

    CComboBox* Combo(int id);
    void SetMeasure(int id, int twips, int scale);
    void Load(int index);
    bool Invalid(int id, LPCTSTR message);
    bool Measure(int id, int scale, int& twips);
    BOOL OnInitDialog() override;
    BOOL OnCommand(WPARAM w, LPARAM l) override;
    void OnOK() override;

public:
    FormattingDialog(CDatabaseType& database, CWnd* parent, Str8* name);
    bool SaveSettings();
};

// Pass an export profile name to edit its shared settings without changing clipboard defaults.
bool EditFormattingSettings(CDatabaseType& type, CWnd* parent, Str8* exportProfile = nullptr);
#endif

#define IDC_FMT_PROFILE 2100
#define IDC_FMT_NAME 2101
#define IDC_FMT_TEXT 2102
#define IDC_FMT_BREAKDOWN 2103
#define IDC_FMT_GLOSS 2104
#define IDC_FMT_POS 2105
#define IDC_FMT_REFERENCE 2106
#define IDC_FMT_TRANSLATION 2107
#define IDC_FMT_EXCLUDE 2108
#define IDC_FMT_DISPLAY 2109
#define IDC_FMT_REFPLACE 2110
#define IDC_FMT_QUOTES 2111
#define IDC_FMT_ITEXT 2112
#define IDC_FMT_IBREAK 2113
#define IDC_FMT_HIDEPOS 2114
#define IDC_FMT_NUMBER 2115
#define IDC_FMT_PARENS 2116
#define IDC_FMT_ATTRIB 2117
#define IDC_FMT_MORPHS 2118
#define IDC_FMT_JOIN 2119
#define IDC_FMT_GAP 2120
#define IDC_FMT_EXTRA 2121
#define IDC_FMT_INDENT 2122
#define IDC_FMT_WIDTH 2123
