#include "stdafx.h"
#include "toolbox.h"
#include "FormattingSettings.h"
#include "typ.h"
#include "DocxExport.h"
#include "interlin.h"
#include "lng.h"
#include "tools.h"
#include <cmath>
#include <sstream>
#include <iterator>

namespace {
using Profile = CFormattingProfile;
struct CheckBinding { int id; bool Profile::*member; };
struct RoleChoice { LPCTSTR label; Str8 Profile::*member; };
const RoleChoice interlinearRoles[] = {
    {_T("Other"), nullptr}, {_T("Text"), &Profile::text},
    {_T("Morpheme Breaks"), &Profile::breakdown}, {_T("Gloss"), &Profile::gloss},
    {_T("Part of Speech"), &Profile::partOfSpeech}
};
const RoleChoice ordinaryRoles[] = {
    {_T("Other"), nullptr}, {_T("Reference"), &Profile::reference},
    {_T("Free translation"), &Profile::translation}
};
size_t FieldRoleIndex(const Profile& profile, const Str8& marker, bool interlinear)
{
    const auto choices = interlinear ? interlinearRoles : ordinaryRoles;
    const size_t count = interlinear ? std::size(interlinearRoles) : std::size(ordinaryRoles);
    for (size_t i = 1; i < count; ++i)
        if (profile.*(choices[i].member) == marker)
            return i;
    return 0;
}

LPCTSTR FieldRoleLabel(const Profile& profile, const Str8& marker, bool interlinear)
{
    const auto choices = interlinear ? interlinearRoles : ordinaryRoles;
    return choices[FieldRoleIndex(profile, marker, interlinear)].label;
}

const CheckBinding checks[] = {
    {IDC_FMT_NUMBER, &Profile::numberPlaceholder},
    {IDC_FMT_PARENS, &Profile::parenthesizeReference}, {IDC_FMT_ATTRIB, &Profile::trailingAttribution},
    {IDC_FMT_JOIN, &Profile::joinLines}
};

bool IsExcluded(const Profile& profile, const Str8& marker)
{
    const std::string names = " " + std::string(profile.excludedMarkers) + " ";
    return names.find(" " + std::string(marker) + " ") != std::string::npos;
}

void SetExcluded(Profile& profile, const Str8& marker, bool excluded)
{
    std::istringstream input{std::string(profile.excludedMarkers)};
    std::string name;
    Str8 result;
    auto add = [&](const char* item) {
        if (!result.IsEmpty()) result += " ";
        result += item;
    };
    while (input >> name)
        if (name != std::string(marker)) add(name.c_str());
    if (excluded) add(marker);
    profile.excludedMarkers = result;
}

}

CComboBox* FormattingDialog::Combo(int id) { return static_cast<CComboBox*>(GetDlgItem(id)); }

CListCtrl* FormattingDialog::Tiers() { return static_cast<CListCtrl*>(GetDlgItem(IDC_FMT_TIERS)); }
int FormattingDialog::SelectedTier() { return Tiers()->GetNextItem(-1, LVNI_SELECTED); }

void FormattingDialog::PopulateTiers()
{
    editing.InferDefaultRoles(type);
    auto add = [&](const Str8& name) {
        if (!name.IsEmpty() && !editing.FindTier(name))
            editing.tiers.push_back(editing.DefaultTier(name));
    };
    auto processes = type.pintprclst();
    if (processes)
        for (auto proc = processes->pintprcFirst(); proc; proc = processes->pintprcNext(proc))
        {
            if (proc->pmkrFrom()) add(proc->pmkrFrom()->sMarker());
            if (proc->pmkrTo()) add(proc->pmkrTo()->sMarker());
        }
    // Also cover existing markers from an incomplete process definition.
    auto markers = type.pmkrset();
    for (auto marker = markers->pmkrFirst(); marker; marker = markers->pmkrNext(marker))
        if (marker->bInterlinear()) add(marker->sMarker());
    ShowTiers(0);
}

void FormattingDialog::ShowTiers(int index)
{
    const bool wasLoading = loading;
    loading = true;
    auto list = Tiers();
    list->SetRedraw(FALSE);
    list->DeleteAllItems();
    auto addRow = [&](const Str8& name, bool included, bool interlinear) {
        auto marker = type.pmkrset()->pmkrSearch(name);
        int row = list->InsertItem(list->GetItemCount(), swUTF16(name));
        if (marker)
        {
            list->SetItemText(row, 1, swUTF16(marker->sFieldName()));
            if (marker->plng()) list->SetItemText(row, 2, swUTF16(marker->plng()->sName()));
        }
        else list->SetItemText(row, 1, _T("(unavailable)"));
        list->SetItemText(row, 3, FieldRoleLabel(editing, name, interlinear));
        list->SetCheck(row, included && !IsExcluded(editing, name));
    };
    for (const auto& tier : editing.tiers)
        addRow(tier.marker, tier.included, true);
    auto markers = type.pmkrset();
    for (auto marker = markers->pmkrFirst(); marker; marker = markers->pmkrNext(marker))
        if (!editing.FindTier(marker->sMarker()))
            addRow(marker->sMarker(), true, false);
    if (list->GetItemCount())
    {
        list->SetItemState(index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        list->EnsureVisible(index, FALSE);
    }
    list->SetRedraw(TRUE);
    list->Invalidate();
    loading = wasLoading;
    SelectTier();
}

void FormattingDialog::SelectTier()
{
    int row = SelectedTier();
    const bool selectedField = row >= 0 && row < Tiers()->GetItemCount();
    const bool interlinear = selectedField && row < static_cast<int>(editing.tiers.size());
    GetDlgItem(IDC_FMT_UP)->EnableWindow(interlinear && row > 0);
    GetDlgItem(IDC_FMT_DOWN)->EnableWindow(interlinear && row + 1 < static_cast<int>(editing.tiers.size()));
    for (int id : {IDC_FMT_ITALIC, IDC_FMT_ABOVE})
        GetDlgItem(id)->EnableWindow(interlinear && Tiers()->GetCheck(row));

    auto combo = Combo(IDC_FMT_ROLE);
    combo->EnableWindow(selectedField);
    combo->ResetContent();
    int role = -1;
    if (selectedField)
    {
        const Str8 marker = sUTF8(Tiers()->GetItemText(row, 0));
        const auto choices = interlinear ? interlinearRoles : ordinaryRoles;
        const size_t count = interlinear ? std::size(interlinearRoles) : std::size(ordinaryRoles);
        for (size_t i = 0; i < count; ++i)
            combo->AddString(choices[i].label);
        role = static_cast<int>(FieldRoleIndex(editing, marker, interlinear));
    }
    combo->SetCurSel(role);
    CheckDlgButton(IDC_FMT_ITALIC, interlinear && editing.tiers[row].italic);
    CheckDlgButton(IDC_FMT_ABOVE, interlinear && editing.tiers[row].above);
}

BOOL FormattingDialog::OnNotify(WPARAM w, LPARAM l, LRESULT* result)
{
    auto header = reinterpret_cast<NMHDR*>(l);
    if (!loading && header->idFrom == IDC_FMT_TIERS && header->code == LVN_ITEMCHANGED)
    {
        const auto& change = *reinterpret_cast<NMLISTVIEW*>(l);
        int row = change.iItem;
        if (row >= 0 && row < Tiers()->GetItemCount())
        {
            if ((change.uOldState ^ change.uNewState) & LVIS_STATEIMAGEMASK)
            {
                const bool included = Tiers()->GetCheck(row) != FALSE;
                const Str8 marker = sUTF8(Tiers()->GetItemText(row, 0));
                if (row < static_cast<int>(editing.tiers.size()))
                {
                    editing.tiers[row].included = included;
                    if (included) SetExcluded(editing, marker, false);
                }
                else SetExcluded(editing, marker, !included);
                dirty = true;
                UpdateOptions();
            }
            if (change.uChanged & LVIF_STATE) SelectTier();
        }
    }
    return CDialog::OnNotify(w, l, result);
}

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
    if (exportSettings)
    {
        editing = *exportSettings;
        SetMeasure(IDC_FMT_WIDTH, *exportWidth, 1440);
    }
    else
    {
        auto process = static_cast<CDocxExport*>(Combo(IDC_FMT_PROCESS)->GetItemDataPtr(index));
        editing = process->Settings();
        SetMeasure(IDC_FMT_WIDTH, process->Width(), 1440);
    }
    const auto& p = editing;
    PopulateTiers();
    for (auto item : checks)
        CheckDlgButton(item.id, p.*item.member ? BST_CHECKED : BST_UNCHECKED);
    Combo(IDC_FMT_REFPLACE)->SetCurSel(p.referencePosition == Profile::Reference::AfterTranslation ? 1 : 0);
    Combo(IDC_FMT_MORPHS)->SetCurSel(p.alignMorphemes ? 1 : 0);
    UpdateOptions();
    Combo(IDC_FMT_QUOTES)->SetCurSel(static_cast<int>(p.quotes));
    SetMeasure(IDC_FMT_GAP, p.wordGapTwips, 1440);
    SetMeasure(IDC_FMT_EXTRA, p.extraLineTwips, 20);
    SetMeasure(IDC_FMT_INDENT, p.indentTwips, 1440);
    loading = dirty = false;
}

void FormattingDialog::UpdateOptions()
{
    auto included = [this](const Str8& marker) {
        return !marker.IsEmpty() && type.pmkrset()->pmkrSearch(marker) && !IsExcluded(editing, marker);
    };
    const bool reference = included(editing.reference);
    const bool translation = included(editing.translation);
    GetDlgItem(IDC_FMT_REFPLACE)->EnableWindow(reference);
    GetDlgItem(IDC_FMT_PARENS)->EnableWindow(reference);
    GetDlgItem(IDC_FMT_QUOTES)->EnableWindow(translation);
    GetDlgItem(IDC_FMT_ATTRIB)->EnableWindow(translation);
}

BOOL FormattingDialog::OnInitDialog()
{
    CDialog::OnInitDialog();
    auto tiers = Tiers();
    tiers->SetExtendedStyle(LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
    CRect area;
    tiers->GetClientRect(area);
    int width = area.Width() - GetSystemMetrics(SM_CXVSCROLL) - 4;
    const int roleTextWidth = __max(tiers->GetStringWidth(_T("Morpheme Breaks")),
                                    tiers->GetStringWidth(_T("Free translation")));
    const int roleWidth = __max(width / 4, roleTextWidth + 16);
    const int remaining = width - roleWidth;
    tiers->InsertColumn(0, _T("Include"), LVCFMT_LEFT, remaining / 4);
    tiers->InsertColumn(1, _T("Field name"), LVCFMT_LEFT, remaining * 37 / 100);
    tiers->InsertColumn(2, _T("Language encoding"), LVCFMT_LEFT, remaining * 38 / 100);
    tiers->InsertColumn(3, _T("Role"), LVCFMT_LEFT, roleWidth);
    auto list = Combo(IDC_FMT_PROCESS);
    int index = 0;
    if (exportSettings)
    {
        list->AddString(swUTF16(*exportName));
        list->EnableWindow(FALSE);
    }
    else
    {
        auto owner = type.pexpset();
        auto chosen = CDocxExport::ClipboardProcess(*owner);
        for (auto process = owner->pexpFirst(); process; process = owner->pexpNext(process))
            if (auto docx = dynamic_cast<CDocxExport*>(process))
            {
                int row = list->AddString(swUTF16(docx->sName()));
                list->SetItemDataPtr(row, docx);
                if (docx == chosen) index = row;
            }
    }
    for (auto item : {_T("Above"), _T("After translation")})
        Combo(IDC_FMT_REFPLACE)->AddString(item);
    for (auto item : {_T("Merged per word"), _T("Separate columns")})
        Combo(IDC_FMT_MORPHS)->AddString(item);
    for (auto item : {_T("None"), _T("Single"), _T("Double")})
        Combo(IDC_FMT_QUOTES)->AddString(item);
    if (exportSettings)
        SetWindowText(_T("DOCX Formatting Settings"));
    list->SetCurSel(index);
    Load(list->GetCurSel());
    return TRUE;
}

BOOL FormattingDialog::OnCommand(WPARAM w, LPARAM l)
{
    const int id = LOWORD(w), event = HIWORD(w);
    if (!loading && id == IDC_FMT_PROCESS && event == CBN_SELCHANGE)
    {
        auto list = Combo(id);
        if (dirty && MessageBox(_T("Discard unsaved formatting changes?"), _T("Change DOCX export process"),
                                MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
            list->SetCurSel(selected);
        else
            Load(list->GetCurSel());
        return TRUE;
    }
    if (!loading && (id == IDC_FMT_INCLUDE_ALL || id == IDC_FMT_EXCLUDE_ALL) && event == BN_CLICKED)
    {
        const bool include = id == IDC_FMT_INCLUDE_ALL;
        auto list = Tiers();
        for (int row = 0; row < list->GetItemCount(); ++row)
            list->SetCheck(row, include);
        return TRUE;
    }
    if (!loading && id == IDC_FMT_ROLE && event == CBN_SELCHANGE)
    {
        int row = SelectedTier();
        int role = Combo(id)->GetCurSel();
        if (row < 0 || role < 0) return TRUE;
        const Str8 marker = sUTF8(Tiers()->GetItemText(row, 0));
        const bool interlinear = row < static_cast<int>(editing.tiers.size());
        const auto choices = interlinear ? interlinearRoles : ordinaryRoles;
        for (const auto& choice : interlinearRoles)
            if (choice.member && editing.*(choice.member) == marker)
                (editing.*(choice.member)).Empty();
        for (const auto& choice : ordinaryRoles)
            if (choice.member && editing.*(choice.member) == marker)
                (editing.*(choice.member)).Empty();
        if (choices[role].member)
            editing.*(choices[role].member) = marker;
        auto list = Tiers();
        for (int field = 0; field < list->GetItemCount(); ++field)
            list->SetItemText(field, 3, FieldRoleLabel(editing,
                sUTF8(list->GetItemText(field, 0)), field < static_cast<int>(editing.tiers.size())));
        UpdateOptions();
        dirty = true;
        return TRUE;
    }
    if (!loading && (id == IDC_FMT_UP || id == IDC_FMT_DOWN || id == IDC_FMT_ITALIC ||
        id == IDC_FMT_ABOVE) && event == BN_CLICKED)
    {
        int row = SelectedTier();
        if (row < 0 || row >= static_cast<int>(editing.tiers.size())) return TRUE;
        auto& tier = editing.tiers[row];
        if (id == IDC_FMT_UP || id == IDC_FMT_DOWN)
        {
            int target = row + (id == IDC_FMT_UP ? -1 : 1);
            if (target < 0 || target >= static_cast<int>(editing.tiers.size())) return TRUE;
            std::swap(tier, editing.tiers[target]);
            ShowTiers(target);
            Tiers()->SetFocus();
        }
        else if (id == IDC_FMT_ITALIC) tier.italic = IsDlgButtonChecked(id) == BST_CHECKED;
        else tier.above = IsDlgButtonChecked(id) == BST_CHECKED;
        dirty = true;
        return TRUE;
    }
    if (!loading && id > IDC_FMT_PROCESS && id <= IDC_FMT_WIDTH &&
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
    Profile p = editing;
    for (auto item : checks)
        p.*item.member = IsDlgButtonChecked(item.id) == BST_CHECKED;
    p.alignMorphemes = Combo(IDC_FMT_MORPHS)->GetCurSel() == 1;
    p.posOrder = Profile::PosOrder::Source;
    p.referencePosition = Combo(IDC_FMT_REFPLACE)->GetCurSel() == 1 ?
        Profile::Reference::AfterTranslation : Profile::Reference::Above;
    p.quotes = static_cast<Profile::Quotes>(Combo(IDC_FMT_QUOTES)->GetCurSel());
    int width = 0;
    if (!Measure(IDC_FMT_GAP, 1440, p.wordGapTwips) || !Measure(IDC_FMT_EXTRA, 20, p.extraLineTwips) ||
        !Measure(IDC_FMT_INDENT, 1440, p.indentTwips) || !Measure(IDC_FMT_WIDTH, 1440, width))
        return false;
    if (width <= p.indentTwips || width > 9360)
        return Invalid(IDC_FMT_WIDTH, _T("Enter a width greater than the left indent and at most 6.5 inches."));
    if (exportSettings)
    {
        *exportSettings = p;
        *exportWidth = width;
    }
    else
    {
        auto process = static_cast<CDocxExport*>(Combo(IDC_FMT_PROCESS)->GetItemDataPtr(selected));
        process->SetSettings(p, width);
        process->SelectForClipboard();
    }
    return true;
}

FormattingDialog::FormattingDialog(CDatabaseType& database, CWnd* parent, CFormattingProfile* settings,
                                   int* width, const Str8* name)
    : CDialog(IDD_FORMATTED_SETTINGS, parent), type(database), exportSettings(settings),
      exportWidth(width), exportName(name)
{
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
}

bool EditFormattingSettings(CDatabaseType& type, CWnd* parent, CFormattingProfile* settings,
                            int* width, const Str8* name)
{
    if (!settings && !CDocxExport::ClipboardProcess(*type.pexpset()))
    {
        parent->MessageBox(_T("Please add a DOCX export process using File > Export > Add before configuring formatted copy settings."),
                           _T("Formatted Copy Settings"), MB_OK | MB_ICONINFORMATION);
        return false;
    }
    return FormattingDialog(type, parent, settings, width, name).DoModal() == IDOK;
}
