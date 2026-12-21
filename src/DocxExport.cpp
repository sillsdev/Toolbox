#include "stdafx.h"
#include "toolbox.h"
#include "DocxExport.h"
#include "DocxWriter.h"
#include "ChangeTable.h"
#include "sfstream.h"
#include "resource.h"
#include "FileSafety.h"
#include "FormattingSettings.h"
#include "Index.h"
#include "typ.h"
#include "obstream.h"
#include "tools.h"
#include "shw.h"
#include <atlbase.h>
#include <shlwapi.h>
#include <memory>
#pragma comment(lib, "shlwapi.lib")

namespace {
const char section[] = "expDocx";
const char outputFilter[] = "Word Document (*.docx)|*.docx||";

class Properties : public CDialog
{
    CExportProcessSet* owner;
    CDocxExport* existing;
    bool rename;

    BOOL OnInitDialog() override
    {
        CDialog::OnInitDialog();
        SetDlgItemText(IDC_Export_edtName, swUTF16(name));
        SetDlgItemText(IDC_Export_edtCCT, swUTF16(changeTablePath));
        SetDlgItemText(IDC_Export_edtOutputFile, swUTF16(path));
        CheckDlgButton(IDC_Export_chkCheckConsistency, checkConsistency);
        CheckDlgButton(IDC_Export_chkOverwrite, overwrite);
        CheckDlgButton(IDC_Export_chkAddAlphDiv, alphabeticDividers);
        GetDlgItem(IDC_Export_edtName)->EnableWindow(rename);
        return TRUE;
    }

    BOOL OnCommand(WPARAM w, LPARAM l) override
    {
        if (LOWORD(w) == IDC_DOCX_EDIT && HIWORD(w) == BN_CLICKED)
        {
            CString currentName;
            GetDlgItemText(IDC_Export_edtName, currentName);
            currentName.Trim();
            Str8 displayName = sUTF8(currentName);
            EditFormattingSettings(*owner->ptypMyOwner(), this, &settings, &width, &displayName);
            return TRUE;
        }
        if (LOWORD(w) == IDC_Export_btnBrowseCCT && HIWORD(w) == BN_CLICKED)
        {
            CString value;
            GetDlgItemText(IDC_Export_edtCCT, value);
            Str8 selected = sUTF8(value);
            if (CExportProcess::s_bBrowseForChangeTable(selected, IDD_DOCX_EXPORT))
                SetDlgItemText(IDC_Export_edtCCT, swUTF16(selected));
            return TRUE;
        }
        if (LOWORD(w) == IDC_Export_btnBrowseOutputFile && HIWORD(w) == BN_CLICKED)
        {
            CString value;
            GetDlgItemText(IDC_Export_edtOutputFile, value);
            Str8 selected = sUTF8(value);
            int filterIndex = 1;
            if (CExportProcess::s_bExportedFileDlg("docx", FALSE, outputFilter, &filterIndex, selected))
                SetDlgItemText(IDC_Export_edtOutputFile, swUTF16(selected));
            return TRUE;
        }
        return CDialog::OnCommand(w, l);
    }

    void OnOK() override
    {
        CString value;
        GetDlgItemText(IDC_Export_edtName, value);
        value.Trim();
        name = sUTF8(value);
        Str8 message;
        if (!owner->bValidNameDlg(name, existing, message))
        {
            MessageBox(swUTF16(message));
            return;
        }
        GetDlgItemText(IDC_Export_edtCCT, value);
        value.Trim();
        changeTablePath = sUTF8(value);
        AddSettingsPathIfNone(changeTablePath);
        GetDlgItemText(IDC_Export_edtOutputFile, value);
        value.Trim();
        path = sUTF8(value);
        AddSettingsPathIfNone(path);
        if (!path.IsEmpty())
        {
            const auto extension = std::filesystem::u8path(static_cast<const char*>(path)).extension();
            if (extension.empty())
                path += ".docx";
            else if (_wcsicmp(extension.c_str(), L".docx") != 0)
            {
                MessageBox(_T("Choose an output filename with a .docx extension."));
                GetDlgItem(IDC_Export_edtOutputFile)->SetFocus();
                return;
            }
        }
        checkConsistency = IsDlgButtonChecked(IDC_Export_chkCheckConsistency) == BST_CHECKED;
        overwrite = IsDlgButtonChecked(IDC_Export_chkOverwrite) == BST_CHECKED;
        alphabeticDividers = IsDlgButtonChecked(IDC_Export_chkAddAlphDiv) == BST_CHECKED;
        CDialog::OnOK();
    }

public:
    Str8 name, path, changeTablePath;
    BOOL checkConsistency = TRUE;
    BOOL overwrite = FALSE;
    BOOL alphabeticDividers = FALSE;
    CFormattingProfile settings;
    int width = 9360;
    Properties(CExportProcessSet* set, CDocxExport* process, bool allowRename)
        : CDialog(IDD_DOCX_EXPORT), owner(set), existing(process), rename(allowRename)
    {
        settings.InferDefaultRoles(*owner->ptypMyOwner());
    }
};

// Give CC its own scratch files. The source database and existing DOCX
// destination remain untouched until the complete document is published.
class ChangeFiles
{
    std::filesystem::path folder;
public:
    std::filesystem::path input, output;
    explicit ChangeFiles(const std::filesystem::path& destination)
    {
        GUID id;
        wchar_t token[40];
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, token, 40))
            return;
        auto candidate = destination.parent_path() / (std::wstring(token) + L".cc");
        if (!CreateDirectoryW(candidate.c_str(), nullptr))
            return;
        folder = candidate;
        input = folder / L"input.sf";
        output = folder / L"changed.sf";
    }

    ~ChangeFiles()
    {
        if (folder.empty()) return;
        DeleteFileW(input.c_str());
        DeleteFileW(output.c_str());
        RemoveDirectoryW(folder.c_str());
    }

    bool Ready() const { return !folder.empty(); }
};

const char dividerMarker[] = "zzzAlphDiv";

// Use the same divider calculation and SF marker as the RTF export, without
// creating a marker in the user's database type during the export.
class DocxChangeStream : public SF_ostream
{
public:
    explicit DocxChangeStream(std::ostream& output) : SF_ostream(output, FALSE) {}
    void WriteAlphDiv(const char* heading, CDatabaseType*, BOOL) override
    {
        WriteField(dividerMarker, heading);
    }
};

bool AppendChangedRecords(CDocxWriter& writer, CRecordFormatter& formatter,
                          const CFormattingProfile& settings, int width,
                          CDatabaseType& type, CIndex* index, const CRecLookEl* current,
                          CDocxExport::Scope scope, const Str8& changeTable,
                          bool alphabeticDividers, const CMarker* headingMarker,
                          const std::filesystem::path& destination, Str8& error)
{
    if (!bFileExists(changeTable))
    {
        error = Str8(_("Cannot find file:")) + " " + changeTable;
        return false;
    }
    ChangeTable table;
    if (!table.bLoadFromFile(changeTable))
    {
        error = Str8(_("Cannot load Consistent Changes Table:")) + " " + changeTable;
        return false;
    }
    ChangeFiles files(destination);
    if (!files.Ready())
    {
        error = _("Cannot create temporary files for CC export.");
        return false;
    }
    {
        std::ofstream output(files.input, std::ios::binary);
        if (!output)
        {
            error = _("Cannot write temporary Standard Format file for CC export.");
            return false;
        }
        {
            DocxChangeStream sf(output);
            sf.WriteString(index->pindsetMyOwner()->pszHeadInfo());
            CMarkerSubSet all(type.pmkrset());
            if (scope == CDocxExport::Scope::Record)
                index->WriteElement(sf, &type, current, all, FALSE, FALSE);
            else
                index->WriteElements(sf, &type, nullptr, all, FALSE, FALSE, alphabeticDividers);
        }
        output.close();
        if (output.fail())
        {
            error = _("Cannot write temporary Standard Format file for CC export.");
            return false;
        }
    }
    if (!table.bMakeChanges(files.input.u8string().c_str(), files.output.u8string().c_str()))
    {
        error = Str8(_("CC failed:")) + " " + changeTable;
        return false;
    }

    // Parse using a temporary marker set so markers introduced by CC cannot
    // alter the database type. Restore the real markers for existing fields,
    // preserving their styles, language encodings and interlinear properties.
    auto original = type.pmkrset();
    CMarkerSet temporary(original->plngset());
    temporary.SetDefaultLangEnc(original->plngDefault());
    auto key = temporary.pmkrSearch_AddIfNew(type.pmkrRecord()->sMarker());
    temporary.SetRecordMarker(key);
    std::ifstream input(files.output);
    if (!input)
    {
        error = _("Cannot read CC output.");
        return false;
    }
    SF_istream sf(input, &temporary, key, FALSE);
    std::unique_ptr<CRecord> record;
    auto appendRecord = [&](bool hasSeparator) {
        if (!record) return;
        // SF inserts one blank line between records, but not before a divider.
        if (hasSeparator)
        {
            auto last = record->pfldLast();
            const int length = last->GetLength();
            if (length && last->GetChar(length - 1) == '\n')
                last->Delete(length - 1);
        }
        writer.Append(formatter.Format(*record), settings, width);
        record.reset();
    };
    while (!sf.bAtEnd())
    {
        CField* field = nullptr;
        if (!sf.bReadField(&field))
        {
            error = _("Cannot read a field from CC output.");
            return false;
        }
        std::unique_ptr<CField> owned(field);
        if (alphabeticDividers && scope != CDocxExport::Scope::Record &&
            field->pmkr()->sMarker() == dividerMarker)
        {
            appendRecord(false);
            field->TrimRight();
            writer.AppendAlphabeticDivider(field->sContents(), headingMarker);
            continue;
        }
        const bool startsRecord = field->pmkr() == key;
        if (auto marker = original->pmkrSearch(field->pmkr()->sMarker()))
            field->SetMarker(marker);
        if (startsRecord || !record)
        {
            appendRecord(true);
            record.reset(new CRecord(owned.release()));
        }
        else record->Add(owned.release());
    }
    if (input.bad() || (input.fail() && !input.eof()))
    {
        error = _("Cannot read CC output.");
        return false;
    }
    appendRecord(false);
    return true;
}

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
    settings.InferDefaultRoles(*owner->ptypMyOwner());
}

BOOL CDocxExport::Add(CExportProcessSet* owner, CSetEl** result, const CDocxExport* source)
{
    Properties dialog(owner, nullptr, true);
    dialog.name = owner->sUniqueName(source ? (const char*)source->sName() : "DOCX");
    if (source)
    {
        dialog.settings = source->settings;
        dialog.width = source->width;
        dialog.path = source->path;
        dialog.changeTablePath = source->changeTablePath;
        dialog.checkConsistency = source->m_bCheckConsistency;
        dialog.overwrite = source->m_bOverwriteOutputFile;
        dialog.alphabeticDividers = source->m_bAddAlphDiv;
    }
    if (dialog.DoModal() != IDOK) return FALSE;
    auto process = new CDocxExport(dialog.name, owner);
    process->settings = dialog.settings;
    process->width = dialog.width;
    process->path = dialog.path;
    process->changeTablePath = dialog.changeTablePath;
    process->m_bCheckConsistency = dialog.checkConsistency;
    process->m_bOverwriteOutputFile = dialog.overwrite;
    process->m_bAddAlphDiv = dialog.alphabeticDividers;
    owner->Add(process);
    owner->ptypMyOwner()->MarkFormattedSettingsModified();
    *result = process;
    return TRUE;
}

bool CDocxExport::Edit(bool rename)
{
    Properties dialog(m_pexpsetMyOwner, this, rename);
    dialog.name = sName();
    dialog.settings = settings;
    dialog.width = width;
    dialog.path = path;
    dialog.changeTablePath = changeTablePath;
    dialog.checkConsistency = m_bCheckConsistency;
    dialog.overwrite = m_bOverwriteOutputFile;
    dialog.alphabeticDividers = m_bAddAlphDiv;
    if (dialog.DoModal() != IDOK) return false;
    if (rename && dialog.name != sName()) ChangeNameTo(dialog.name);
    settings = dialog.settings;
    m_pexpsetMyOwner->ptypMyOwner()->MarkFormattedSettingsModified();
    width = dialog.width;
    path = dialog.path;
    changeTablePath = dialog.changeTablePath;
    m_bCheckConsistency = dialog.checkConsistency;
    m_bOverwriteOutputFile = dialog.overwrite;
    m_bAddAlphDiv = dialog.alphabeticDividers;
    return true;
}

#ifdef typWritefstream
void CDocxExport::WriteProperties(Object_ofstream& output) const
#else
void CDocxExport::WriteProperties(Object_ostream& output) const
#endif
{
    output.WriteBeginMarker(section, sName());
    settings.Write(output);
    output.WriteBool("formattedClipboard", clipboard);
    output.WriteInteger("widthTwips", width);
    output.WriteProjectPath("docx", path);
    output.WriteProjectPath("cctFile", changeTablePath);
    output.WriteBool("CheckConsistency", m_bCheckConsistency);
    output.WriteBool("OverwriteOutputFile", m_bOverwriteOutputFile);
    output.WriteBool("AddAlphDiv", m_bAddAlphDiv);
    output.WriteEndMarker(section);
}

bool CDocxExport::Read(Object_istream& input, CExportProcessSet* owner, CExportProcess** result)
{
    Str8 name, valid;
    if (!input.bReadBeginMarker(section, name)) return false;
    if (!owner->bValidNameRead(name, "DOCX", valid)) name = valid;
    auto process = new CDocxExport(name, owner);
    BOOL clipboard = FALSE;
    while (!input.bAtEnd())
    {
        if (process->settings.Read(input) ||
            input.bReadBool("formattedClipboard", clipboard) ||
            input.bReadProjectPath("docx", process->path) ||
            input.bReadProjectPath("cctFile", process->changeTablePath) ||
            input.bReadBool("CheckConsistency", process->m_bCheckConsistency) ||
            input.bReadBool("OverwriteOutputFile", process->m_bOverwriteOutputFile) ||
            input.bReadBool("AddAlphDiv", process->m_bAddAlphDiv) ||
            input.bReadInteger("widthTwips", process->width))
            continue;
        if (input.bEnd(section)) break;
    }
    if (process->width <= 0 || process->width > 9360) process->width = 9360;
    AddSettingsPathIfNone(process->path);
    AddSettingsPathIfNone(process->changeTablePath);
    process->settings.InferDefaultRoles(*owner->ptypMyOwner());
    process->clipboard = clipboard != FALSE;
    *result = process;
    return true;
}

void CDocxExport::SetSettings(const CFormattingProfile& value, int widthTwips)
{
    settings = value;
    width = widthTwips;
    m_pexpsetMyOwner->ptypMyOwner()->MarkFormattedSettingsModified();
}

CDocxExport* CDocxExport::ClipboardProcess(CExportProcessSet& owner)
{
    CDocxExport* first = nullptr;
    for (auto process = owner.pexpFirst(); process; process = owner.pexpNext(process))
        if (auto docx = dynamic_cast<CDocxExport*>(process))
        {
            if (docx->clipboard) return docx;
            if (!first) first = docx;
        }
    return first;
}

void CDocxExport::SelectForClipboard()
{
    for (auto process = m_pexpsetMyOwner->pexpFirst(); process;
         process = m_pexpsetMyOwner->pexpNext(process))
        if (auto docx = dynamic_cast<CDocxExport*>(process))
            docx->clipboard = docx == this;
    m_pexpsetMyOwner->ptypMyOwner()->MarkFormattedSettingsModified();
}

void CDocxExport::WritePaths(std::ofstream& output)
{
    if (!changeTablePath.IsEmpty())
        output << changeTablePath << "\n";
}

bool CDocxExport::Save(CIndex* index, const CRecLookEl* current, Scope scope,
                       const wchar_t* database, const wchar_t* destination, Str8* error) const
{
    if (!index || (scope == Scope::Record && !current) || !CanExportTo(database, destination) ||
        _wcsicmp(std::filesystem::path(destination).extension().c_str(), L".docx") != 0)
        return false;
    auto type = m_pexpsetMyOwner->ptypMyOwner();
    CRecordFormatter formatter(type->pintprclst(), nullptr, settings);
    CDocxWriter writer;
    if (scope == Scope::Database)
        index = index->pindsetMyOwner()->pindRecordOwner();
    const CMarker* headingMarker = type->pmkrset()->pmkrSearch(dividerMarker);
    if (!headingMarker) headingMarker = index->pmkrPriKey();
    if (!changeTablePath.IsEmpty())
    {
        if (bFileExists(changeTablePath) && !CanExportTo(swUTF16(changeTablePath), destination))
        {
            if (error) *error = _("Cannot overwrite the Consistent Changes Table.");
            return false;
        }
        Str8 failure;
        if (!AppendChangedRecords(writer, formatter, settings, width, *type, index, current,
                                  scope, changeTablePath, m_bAddAlphDiv != FALSE, headingMarker, destination, failure))
        {
            if (error) *error = failure;
            return false;
        }
    }
    else if (scope == Scope::Record)
        writer.Append(formatter.Format(*current->prec()), settings, width);
    else
    {
        // Match the existing text-file export's adjacent reference handling.
        const bool collapse = type->bTextFile() && index->pmkrPriKey() == type->pmkrRef();
        CRecord* previous = nullptr;
        const CMChar* previousHeading = nullptr;
        for (auto entry = index->prelFirst(); entry; entry = index->prelNext(entry))
        {
            auto record = entry->prec();
            if (!collapse || record != previous)
            {
                Str8 heading;
                if (m_bAddAlphDiv && index->NewAlphabeticDivider(*entry, previousHeading, heading))
                    writer.AppendAlphabeticDivider(heading, headingMarker);
                writer.Append(formatter.Format(*record), settings, width);
            }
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
    if (!changeTablePath.IsEmpty() && !bFileExists(changeTablePath))
    {
        message = Str8(_("Cannot find file:")) + " " + changeTablePath;
        return FALSE;
    }
    if (m_bCheckConsistency && !bCheckConsistency(index))
        return TRUE;
    if (!m_bChainedTo && !Shw_app().bSaveAllFiles()) return FALSE;
    Str8 selected = path;
    if (!s_bChooseExportFile("docx", outputFilter, m_bOverwriteOutputFile, selected))
        return TRUE;
    const auto scope = m_pexpsetMyOwner->bCurrentRecord() ? Scope::Record :
        m_pexpsetMyOwner->bCurrentWindow() ? Scope::Window : Scope::Database;
    Str8 failure;
    if (!Save(index, current, scope, swUTF16(database), swUTF16(selected), &failure))
    {
        message = failure.IsEmpty() ? Str8(_("Cannot save the DOCX file:")) + " " + selected : failure;
        return FALSE;
    }
    if (path != selected)
    {
        path = selected;
        m_pexpsetMyOwner->ptypMyOwner()->MarkFormattedSettingsModified();
    }
    if (m_pexpsetMyOwner->bAutoOpen() && !bAutoOpen(path, message))
        return FALSE;
    return TRUE;
}
