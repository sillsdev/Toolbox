#include "stdafx.h"
#include "toolbox.h"
#include "FormattingSettings.h"
#include "typ.h"
#include "tools.h"
#include <cmath>

namespace {
using Profile = CFormattingProfile;
struct TextBinding { int id; Str8 Profile::*member; };
const TextBinding texts[] = {
    {IDC_FMT_NAME, &Profile::name}, {IDC_FMT_TEXT, &Profile::text},
    {IDC_FMT_BREAKDOWN, &Profile::breakdown}, {IDC_FMT_GLOSS, &Profile::gloss},
    {IDC_FMT_POS, &Profile::partOfSpeech}, {IDC_FMT_REFERENCE, &Profile::reference},
    {IDC_FMT_TRANSLATION, &Profile::translation}, {IDC_FMT_EXCLUDE, &Profile::excludedMarkers}
};
struct CheckBinding { int id; bool Profile::*member; };
const CheckBinding checks[] = {
    {IDC_FMT_ITEXT, &Profile::italicText}, {IDC_FMT_IBREAK, &Profile::italicBreakdown},
    {IDC_FMT_HIDEPOS, &Profile::hidePartOfSpeech}, {IDC_FMT_NUMBER, &Profile::numberPlaceholder},
    {IDC_FMT_PARENS, &Profile::parenthesizeReference}, {IDC_FMT_ATTRIB, &Profile::trailingAttribution},
    {IDC_FMT_MORPHS, &Profile::alignMorphemes}, {IDC_FMT_JOIN, &Profile::joinLines}
};

}

CComboBox* FormattingDialog::Combo(int id) { return static_cast<CComboBox*>(GetDlgItem(id)); }

void FormattingDialog::SetMeasure(int id, int twips, int scale)
{
    CString value;
    value.Format(_T("%.8g"), double(twips) / scale);
    SetDlgItemText(id, value);
}

void FormattingDialog::Load(int index)
{
    loading = true;
    selected = index;
    CString name;
    Combo(IDC_FMT_PROFILE)->GetLBText(index, name);
    const Profile p = type.FormattingProfiles().Get(sUTF8(name));
    for (auto item : texts)
        SetDlgItemText(item.id, swUTF16(p.*item.member));
    for (auto item : checks)
        CheckDlgButton(item.id, p.*item.member ? BST_CHECKED : BST_UNCHECKED);
    Combo(IDC_FMT_DISPLAY)->SetCurSel(p.hideText ? 2 : p.separateText ? 1 : 0);
    Combo(IDC_FMT_REFPLACE)->SetCurSel(static_cast<int>(p.referencePosition));
    Combo(IDC_FMT_QUOTES)->SetCurSel(static_cast<int>(p.quotes));
    SetMeasure(IDC_FMT_GAP, p.wordGapTwips, 1440);
    SetMeasure(IDC_FMT_EXTRA, p.extraLineTwips, 20);
    SetMeasure(IDC_FMT_INDENT, p.indentTwips, 1440);
    loading = dirty = false;
}

BOOL FormattingDialog::OnInitDialog()
{
    CDialog::OnInitDialog();
    const auto& profiles = type.FormattingProfiles();
    auto list = Combo(IDC_FMT_PROFILE);
    list->AddString(_T("Complete text"));
    list->AddString(_T("Paper example"));
    for (const auto& profile : profiles.Custom())
        if (list->FindStringExact(-1, swUTF16(profile.name)) == CB_ERR)
            list->AddString(swUTF16(profile.name));
    for (auto item : {_T("Aligned"), _T("Above table"), _T("Hidden")})
        Combo(IDC_FMT_DISPLAY)->AddString(item);
    for (auto item : {_T("Above"), _T("Hidden"), _T("After translation")})
        Combo(IDC_FMT_REFPLACE)->AddString(item);
    for (auto item : {_T("None"), _T("Single"), _T("Double")})
        Combo(IDC_FMT_QUOTES)->AddString(item);
    if (exportName)
        SetWindowText(_T("DOCX Formatting Settings"));
    GetDlgItem(IDC_FMT_WIDTH)->EnableWindow(!exportName);
    SetMeasure(IDC_FMT_WIDTH, profiles.ClipboardWidth(), 1440);
    int index = list->FindStringExact(-1, swUTF16(exportName ? *exportName : profiles.ClipboardName()));
    list->SetCurSel(index == CB_ERR ? 0 : index);
    Load(list->GetCurSel());
    return TRUE;
}

BOOL FormattingDialog::OnCommand(WPARAM w, LPARAM l)
{
    const int id = LOWORD(w), event = HIWORD(w);
    if (!loading && id == IDC_FMT_PROFILE && event == CBN_SELCHANGE)
    {
        auto list = Combo(id);
        if (dirty && MessageBox(_T("Discard unsaved profile changes?"), _T("Change profile"),
                                MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
            list->SetCurSel(selected);
        else
            Load(list->GetCurSel());
        return TRUE;
    }
    if (!loading && id > IDC_FMT_PROFILE && id < IDC_FMT_WIDTH &&
        (event == EN_CHANGE || event == CBN_SELCHANGE || event == BN_CLICKED))
        dirty = true;
    return CDialog::OnCommand(w, l);
}

bool FormattingDialog::Invalid(int id, LPCTSTR message)
{
    MessageBox(message, _T("Formatting Settings"), MB_OK | MB_ICONEXCLAMATION);
    GetDlgItem(id)->SetFocus();
    return false;
}

bool FormattingDialog::Measure(int id, int scale, int& twips)
{
    CString value;
    GetDlgItemText(id, value);
    value.Trim();
    TCHAR* end = nullptr;
    const double result = _tcstod(value, &end) * scale;
    if (value.IsEmpty() || *end || !std::isfinite(result) || result < 0 || result > 1000000)
        return Invalid(id, _T("Enter a nonnegative measurement in the units shown."));
    twips = static_cast<int>(std::round(result));
    return true;
}

void FormattingDialog::OnOK()
{
    if (SaveSettings())
        CDialog::OnOK();
}

bool FormattingDialog::SaveSettings()
{
    Profile p;
    for (auto item : texts)
    {
        CString value;
        GetDlgItemText(item.id, value);
        value.Trim();
        if (item.id == IDC_FMT_NAME && value.IsEmpty())
        {
            Invalid(item.id, _T("Enter a profile name."));
            return false;
        }
        if (item.id != IDC_FMT_NAME && (value.Find(_T('\\')) >= 0 ||
            (item.id != IDC_FMT_EXCLUDE && value.FindOneOf(_T(" \t")) >= 0)))
        {
            Invalid(item.id, _T("Enter marker names without backslashes or internal spaces."));
            return false;
        }
        p.*item.member = sUTF8(value);
    }
    for (auto item : checks)
        p.*item.member = IsDlgButtonChecked(item.id) == BST_CHECKED;
    p.hideText = Combo(IDC_FMT_DISPLAY)->GetCurSel() == 2;
    p.separateText = Combo(IDC_FMT_DISPLAY)->GetCurSel() == 1;
    p.referencePosition = static_cast<Profile::Reference>(Combo(IDC_FMT_REFPLACE)->GetCurSel());
    p.quotes = static_cast<Profile::Quotes>(Combo(IDC_FMT_QUOTES)->GetCurSel());
    int width = 0;
    if (!Measure(IDC_FMT_GAP, 1440, p.wordGapTwips) || !Measure(IDC_FMT_EXTRA, 20, p.extraLineTwips) ||
        !Measure(IDC_FMT_INDENT, 1440, p.indentTwips) || !Measure(IDC_FMT_WIDTH, 1440, width))
        return false;
    if (!exportName && width <= p.indentTwips)
    {
        Invalid(IDC_FMT_WIDTH, _T("Clipboard width must exceed the left indent."));
        return false;
    }
    auto list = Combo(IDC_FMT_PROFILE);
    int existing = list->FindStringExact(-1, swUTF16(p.name));
    if (existing != CB_ERR)
    {
        CString original;
        list->GetLBText(existing, original);
        p.name = sUTF8(original);
        if (existing != selected && MessageBox(_T("Replace this existing profile?"),
            _T("Save profile"), MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
            return false;
    }
    if (exportName)
    {
        if (!type.SaveFormattingProfile(p)) return false;
        *exportName = p.name;
    }
    else if (!type.SaveClipboardProfile(p, width))
        return false;
    return true;
}

FormattingDialog::FormattingDialog(CDatabaseType& database, CWnd* parent, Str8* name)
    : CDialog(IDD_FORMATTED_SETTINGS, parent), type(database), exportName(name) {}

bool EditFormattingSettings(CDatabaseType& type, CWnd* parent, Str8* exportProfile)
{
    return FormattingDialog(type, parent, exportProfile).DoModal() == IDOK;
}

