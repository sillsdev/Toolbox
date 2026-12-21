#include "stdafx.h"
#include "toolbox.h"
#include "DocxExport.h"
#include "DocxWriter.h"
#include "FileSafety.h"
#include "FormattingSettings.h"
#include "Index.h"
#include "typ.h"
#include "obstream.h"
#include "tools.h"
#include "shw.h"
#include <atlbase.h>
#include <shlwapi.h>
#include <cmath>
#pragma comment(lib, "shlwapi.lib")

namespace {
const char section[] = "expDocx";

class Properties : public CDialog
{
    CExportProcessSet* owner;
    CDocxExport* existing;
    bool rename;

    CComboBox* Profiles() { return static_cast<CComboBox*>(GetDlgItem(IDC_DOCX_PROFILE)); }

    void Populate()
    {
        auto combo = Profiles();
        combo->ResetContent();
        combo->AddString(_T("Complete text"));
        combo->AddString(_T("Paper example"));
        for (const auto& item : owner->ptypMyOwner()->FormattingProfiles().Custom())
            if (combo->FindStringExact(-1, swUTF16(item.name)) == CB_ERR)
                combo->AddString(swUTF16(item.name));
        int index = combo->FindStringExact(-1, swUTF16(profile));
        combo->SetCurSel(index == CB_ERR ? 0 : index);
    }

    BOOL OnInitDialog() override
    {
        CDialog::OnInitDialog();
        SetDlgItemText(IDC_DOCX_NAME, swUTF16(name));
        GetDlgItem(IDC_DOCX_NAME)->EnableWindow(rename);
        CString value;
        value.Format(_T("%.8g"), width / 1440.0);
        SetDlgItemText(IDC_DOCX_WIDTH, value);
        Populate();
        return TRUE;
    }

    Str8 Selected()
    {
        CString value;
        Profiles()->GetLBText(Profiles()->GetCurSel(), value);
        return sUTF8(value);
    }

    BOOL OnCommand(WPARAM w, LPARAM l) override
    {
        if (LOWORD(w) == IDC_DOCX_EDIT && HIWORD(w) == BN_CLICKED)
        {
            profile = Selected();
            if (EditFormattingSettings(*owner->ptypMyOwner(), this, &profile))
                Populate();
            return TRUE;
        }
        return CDialog::OnCommand(w, l);
    }

    void OnOK() override
    {
        CString value;
        GetDlgItemText(IDC_DOCX_NAME, value);
        value.Trim();
        name = sUTF8(value);
        Str8 message;
        if (!owner->bValidNameDlg(name, existing, message))
        {
            MessageBox(swUTF16(message));
            return;
        }
        profile = Selected();
        GetDlgItemText(IDC_DOCX_WIDTH, value);
        value.Trim();
        TCHAR* end = nullptr;
        double twips = _tcstod(value, &end) * 1440;
        const auto settings = owner->ptypMyOwner()->FormattingProfiles().Get(profile);
        if (!std::isfinite(twips) || *end || std::round(twips) <= settings.indentTwips ||
            std::round(twips) > 9360)
        {
            MessageBox(_T("Enter a width greater than the profile indent and at most 6.5 inches."));
            GetDlgItem(IDC_DOCX_WIDTH)->SetFocus();
            return;
        }
        width = static_cast<int>(std::round(twips));
        CDialog::OnOK();
    }

public:
    Str8 name, profile = "Complete text";
    int width = 9360;
    Properties(CExportProcessSet* set, CDocxExport* process, bool allowRename)
        : CDialog(IDD_DOCX_EXPORT), owner(set), existing(process), rename(allowRename) {}
};

// Package into a fresh sibling file. Never truncate the destination on failure.
bool Publish(const CDocxWriter& writer, const std::filesystem::path& destination)
{
    GUID id;
    wchar_t token[40];
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, token, 40))
        return false;
    auto temp = destination.parent_path() / (std::wstring(token) + L".tmp");
    CComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(temp.c_str(), STGM_READWRITE | STGM_SHARE_EXCLUSIVE,
        FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &stream);
    if (FAILED(hr)) return false;
    hr = writer.Write(stream);
    if (SUCCEEDED(hr)) hr = stream->Commit(STGC_DEFAULT);
    stream.Release();
    if (SUCCEEDED(hr) && MoveFileExW(temp.c_str(), destination.c_str(),
                                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(temp.c_str());
    return false;
}
}

CDocxExport::CDocxExport(const char* name, CExportProcessSet* owner)
    : CExportProcess(name, owner)
{
    m_bCheckConsistency = FALSE;
}

BOOL CDocxExport::Add(CExportProcessSet* owner, CSetEl** result, const CDocxExport* source)
{
    Properties dialog(owner, nullptr, true);
    dialog.name = owner->sUniqueName(source ? (const char*)source->sName() : "DOCX");
    if (source)
    {
        dialog.profile = source->profile;
        dialog.width = source->width;
    }
    if (dialog.DoModal() != IDOK) return FALSE;
    auto process = new CDocxExport(dialog.name, owner);
    process->profile = dialog.profile;
    process->width = dialog.width;
    owner->Add(process);
    *result = process;
    return TRUE;
}

bool CDocxExport::Edit(bool rename)
{
    Properties dialog(m_pexpsetMyOwner, this, rename);
    dialog.name = sName();
    dialog.profile = profile;
    dialog.width = width;
    if (dialog.DoModal() != IDOK) return false;
    if (rename && dialog.name != sName()) ChangeNameTo(dialog.name);
    profile = dialog.profile;
    width = dialog.width;
    return true;
}

#ifdef typWritefstream
void CDocxExport::WriteProperties(Object_ofstream& output) const
#else
void CDocxExport::WriteProperties(Object_ostream& output) const
#endif
{
    output.WriteBeginMarker(section, sName());
    output.WriteString("profile", profile);
    output.WriteInteger("widthTwips", width);
    output.WriteProjectPath("docx", path);
    output.WriteEndMarker(section);
}

bool CDocxExport::Read(Object_istream& input, CExportProcessSet* owner, CExportProcess** result)
{
    Str8 name, valid;
    if (!input.bReadBeginMarker(section, name)) return false;
    if (!owner->bValidNameRead(name, "DOCX", valid)) name = valid;
    auto process = new CDocxExport(name, owner);
    while (!input.bAtEnd())
    {
        if (input.bReadString("profile", process->profile) ||
            input.bReadProjectPath("docx", process->path) ||
            input.bReadInteger("widthTwips", process->width))
            continue;
        if (input.bEnd(section)) break;
    }
    if (process->width <= 0 || process->width > 9360) process->width = 9360;
    *result = process;
    return true;
}

bool CDocxExport::Save(CIndex* index, const CRecLookEl* current, Scope scope,
                       const wchar_t* database, const wchar_t* destination) const
{
    if (!index || (scope == Scope::Record && !current) || !CanExportTo(database, destination) ||
        _wcsicmp(std::filesystem::path(destination).extension().c_str(), L".docx") != 0)
        return false;
    auto type = m_pexpsetMyOwner->ptypMyOwner();
    auto settings = type->FormattingProfiles().Get(profile);
    CRecordFormatter formatter(type->pintprclst(), nullptr, settings);
    CDocxWriter writer;
    if (scope == Scope::Record)
        writer.Append(formatter.Format(*current->prec()), settings, width);
    else
    {
        if (scope == Scope::Database)
            index = index->pindsetMyOwner()->pindRecordOwner();
        // Match the existing text-file export's adjacent reference handling.
        const bool collapse = type->bTextFile() && index->pmkrPriKey() == type->pmkrRef();
        CRecord* previous = nullptr;
        for (auto entry = index->prelFirst(); entry; entry = index->prelNext(entry))
        {
            auto record = entry->prec();
            if (!collapse || record != previous)
                writer.Append(formatter.Format(*record), settings, width);
            previous = record;
        }
    }
    HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) return false;
    const bool saved = Publish(writer, destination);
    if (SUCCEEDED(init)) CoUninitialize();
    return saved;
}

BOOL CDocxExport::bExport(CIndex* index, const CRecLookEl* current, const Str8& database, Str8& message)
{
    if (m_pexpsetMyOwner->bShowProperties() && !m_bChainedTo && !Edit(false))
        return TRUE;
    if (!m_bChainedTo && !Shw_app().bSaveAllFiles()) return FALSE;
    int filter = 1;
    Str8 selected = path.IsEmpty() ? Str8("Toolbox.docx") : path;
    if (!s_bExportedFileDlg("docx", TRUE, "Word document (*.docx)|*.docx||", &filter, selected))
        return TRUE;
    const auto scope = m_pexpsetMyOwner->bCurrentRecord() ? Scope::Record :
        m_pexpsetMyOwner->bCurrentWindow() ? Scope::Window : Scope::Database;
    if (!Save(index, current, scope, swUTF16(database), swUTF16(selected)))
    {
        message = Str8("Cannot save the Word document. Choose a writable .docx file: ") + selected;
        return FALSE;
    }
    path = selected;
    return TRUE;
}

