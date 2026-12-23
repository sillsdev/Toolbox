#include "test_common.h"
#include "crecpos.h"
#include "InterlinearStructure.h"
#include "xml.h"
#include <sstream>
#include "interlin.h"
#include "typ.h"
#include "mainfrm.h"
#include "Index.h"
#include "InterlinearLayout.h"
#include "resource.h"
#include "FormattingSettings.h"
#include "DocxExport.h"
#include "font.h"
#include "DocxWriter.h"
#include "ClipboardWriter.h"
#include "lng.h"
#include "obstream.h"
#include <atlbase.h>
#include <msopc.h>

namespace {
// Capture the exact fields passed to XML before rendering or whitespace trimming.
struct FieldCapture : Field_ostream
{
    explicit FieldCapture(std::ostream& output) : Field_ostream(output, FALSE) {}
    void WriteField(const CField* field, BOOL first) override
    {
        m_ios << (first ? "^" : "|") << field->pmkr()->sMarker()
              << ":" << field->sContents();
    }
};

struct Example
{
    CLangEncSet languages{"1.0", ""};
    CMarkerSet markers{&languages};
    CMarker* text = markers.pmkrAdd_MarkAsNew("tx");
    CMarker* parse = markers.pmkrAdd_MarkAsNew("mb");
    CMarker* gloss = markers.pmkrAdd_MarkAsNew("gl");
    CMarker* note = markers.pmkrAdd_MarkAsNew("nt");

    Example()
    {
        CMarker_Test::SetInterlinear(text, TRUE);
        CMarker_Test::SetInterlinear(parse);
        CMarker_Test::SetInterlinear(gloss);
    }
};
}

TEST_CASE_FIXTURE(Example, "Interlinear structure preserves field offsets and XML order")
{
    CRecord record(new CField(text, "cats    run"));
    record.Add(new CField(parse,   "cat -s  run"));
    auto meanings = new CField(gloss, "CAT PL  SPRINT");
    record.Add(meanings);
    auto after = new CField(note, "outside");
    record.Add(after);
    CRecPos start(0, record.pfldFirst(), &record);
    CInterlinearBundle bundle;
    REQUIRE(CInterlinearBundleReader::TryRead(start, parse, bundle));
    CHECK(record.pfldNext(bundle.last) == after);
    REQUIRE(bundle.words.size() == 2);
    REQUIRE(bundle.words[0].morphemes.size() == 2);
    REQUIRE(bundle.words[0].morphemes[1].size() == 2);
    auto suffix = bundle.words[0].morphemes[1][1];
    CHECK(suffix.field == meanings);
    CHECK(suffix.begin == 4);
    CHECK(suffix.end == 8);
    REQUIRE(bundle.words[1].morphemes.size() == 1);
    REQUIRE(bundle.words[1].morphemes[0].size() == 2);
    CHECK(bundle.words[1].morphemes[0][1].end == meanings->GetLength());

    for (bool filtered : {false, true})
    {
        CMarkerSubSet subset(&markers, !filtered);
        if (filtered)
        {
            subset.Include(text, TRUE);
            subset.Include(gloss, TRUE);
        }
        std::ostringstream data;
        FieldCapture output(data);
        CHECK(WriteInterlinearXml(output, start, parse, subset, TRUE) == meanings);
        const char* expected = filtered
            ? "^tx:cats    |gl:CAT |gl:PL  |tx:run|gl:SPRINT"
            : "^tx:cats    |mb:cat |gl:CAT |mb:-s  |gl:PL  |tx:run|mb:run|gl:SPRINT";
        CHECK(data.str() == expected);
    }
    CHECK(meanings->sContents() == "CAT PL  SPRINT");
}

TEST_CASE_FIXTURE(Example, "Interlinear structure handles missing tiers and adjacent bundles")
{
    CRecord record(new CField(text, "a b"));
    record.Add(new CField(gloss, "A B"));
    auto next = new CField(text, "");
    record.Add(next);
    auto empty = new CField(parse, "");
    record.Add(empty);
    auto single = new CField(text, "unannotated");
    record.Add(single);
    CInterlinearBundle bundle;
    REQUIRE(CInterlinearBundleReader::TryRead(CRecPos(0, record.pfldFirst(), &record), parse, bundle));
    CHECK(record.pfldNext(bundle.last) == next);
    REQUIRE(bundle.words.size() == 2);
    CHECK(bundle.words.front().tiers.size() == 2);
    CHECK(bundle.words.front().morphemes.empty());
    REQUIRE(CInterlinearBundleReader::TryRead(CRecPos(0, next, &record), parse, bundle));
    CHECK(bundle.words.empty());
    CHECK(bundle.last == empty);
    CHECK_FALSE(CInterlinearBundleReader::TryRead(CRecPos(0, single, &record), parse, bundle));
    CHECK(bundle.last == empty);
}

TEST_CASE_FIXTURE(Example, "Interlinear XML retains the legacy final tier pass without a parse")
{
    CRecord record(new CField(text, "one"));
    record.Add(new CField(gloss, "A B"));
    CMarkerSubSet subset(&markers);
    std::ostringstream data;
    FieldCapture output(data);
    CRecPos start(0, record.pfldFirst(), &record);
    CHECK(WriteInterlinearXml(output, start, nullptr, subset, TRUE) == record.pfldLast());
    CHECK(data.str() == "^tx:one|gl:A B|gl:A |gl:B");
}

TEST_CASE_FIXTURE(Example, "Interlinear spans retain UTF-8 bytes and an empty gloss")
{
    CRecord record(new CField(text, "caf\xc3\xa9"));
    record.Add(new CField(parse, "caf\xc3\xa9"));
    record.Add(new CField(gloss, ""));
    CInterlinearBundle bundle;
    REQUIRE(CInterlinearBundleReader::TryRead(CRecPos(0, record.pfldFirst(), &record), parse, bundle));
    REQUIRE(bundle.words.size() == 1);
    REQUIRE(bundle.words[0].morphemes.size() == 1);
    const auto& tiers = bundle.words[0].morphemes[0];
    REQUIRE(tiers.size() == 2);
    CHECK(tiers[0].end == 5);
    CHECK(tiers[1].begin == tiers[1].end);
}

namespace {
// The console runner has no WinMain. Initialize MFC once even when
// multiple dialog tests run in the same process or in a different order.
bool InitializeDialogResources()
{
    static const BOOL ready = AfxWinInit(GetModuleHandle(nullptr), nullptr, GetCommandLine(), SW_HIDE);
    return ready != FALSE;
}

struct DictionaryProject
{
    CMainFrame frame;
    CShwApp* app = static_cast<CShwApp*>(Shw_papp());
    CWnd* previous = app->m_pMainWnd;
    fs::path folder = fs::temp_directory_path() /
        ("ToolboxXml-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));

    DictionaryProject()
    {
        REQUIRE_FALSE(app->bProjectOpen());
        // Project setup queries the main window for a status bar.
        HWND window = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0,
            HWND_MESSAGE, nullptr, GetModuleHandle(nullptr), nullptr);
        REQUIRE(window != nullptr);
        REQUIRE(frame.Attach(window));
        REQUIRE(fs::create_directory(folder));
        app->m_pMainWnd = &frame;
    }
    ~DictionaryProject()
    {
        CShwApp_Test::ResetProject(app);
        app->m_pMainWnd = previous;
        ::DestroyWindow(frame.Detach());
        std::error_code error;
        fs::remove_all(folder, error);
        CHECK_FALSE(error);
    }
};
}

TEST_CASE_FIXTURE(DictionaryProject, "Dictionary XML exports complete records with and without a parse tier")
{
    const auto path = folder / "Garden.prj";
    std::ofstream(path) << "\\+ShProjectSettings\n\\AutoWrap\n\\-ShProjectSettings\n";
    auto& project = CShwApp_Test::Project(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    auto type = project->ptypset()->ptypNew("Garden", "entry");
    auto markers = type->pmkrset();
    auto marker = [&](const char* name) {
        return markers->pmkrSearch_AddIfNew(name, type->pmkrRecord(), name);
    };
    auto line = marker("line");
    auto parts = marker("parts");
    auto gloss = marker("sense");
    auto freeText = marker("translation");
    auto note = marker("comment");
    auto processes = type->pintprclst();
    auto parse = new CLookupProc(processes, TRUE);
    parse->SetMarkers(line, parts);
    processes->Add(parse);
    auto lookup = new CLookupProc(processes, FALSE);
    lookup->SetMarkers(parts, gloss);
    processes->Add(lookup);
    markers->SetInterlinear(processes);
    markers->SetAllLevels();

    CIndexSet indices(type, 80, FALSE);
    auto first = new CRecord(new CField(type->pmkrRecord(), "bloom"));
    first->Add(new CField(note, "spring"));
    first->Add(new CField(line,  "buds    open"));
    first->Add(new CField(parts, "bud -s  open"));
    first->Add(new CField(gloss, "BUD PL  OPEN"));
    first->Add(new CField(freeText, "Flowers unfold."));
    first->Add(new CField(freeText, "Blossoms appear."));
    first->Add(new CField(note, "summer"));
    first->Add(new CField(line, "grow"));
    first->Add(new CField(parts, "grow"));
    first->Add(new CField(gloss, "GROW"));
    first->Add(new CField(note, "end of season"));
    indices.AddRecord(first);
    indices.AddRecord(new CRecord(new CField(type->pmkrRecord(), "soil")));
    auto index = indices.pindRecordOwner();
    REQUIRE(index->lNumRecEls() == 2);

    // Both formatting paths use the same process list and record.
    CRecordFormatter formatter(processes);
    auto mixed = formatter.Format(*first);
    REQUIRE(mixed.size() == 8);
    CHECK(std::get<CFormattedField>(mixed[0]).source.field == first->pfldFirst());
    const auto& words = std::get<CFormattedBundle>(mixed[2]);
    REQUIRE(words.size() == 2);
    auto measured = WrapInterlinear(words, CFormattingProfile{}, 10000);
    REQUIRE(measured.size() == 1);
    CHECK(measured[0].width > 72);
    auto aligned = CFormattingProfile{};
    aligned.alignMorphemes = true;
    auto full = WrapInterlinear(words, aligned, 10000);
    REQUIRE(full.size() == 1);
    REQUIRE(full[0].columns.size() == 2);
    REQUIRE(full[0].columns.front().size() == 2);
    const auto exact = full[0].width;
    CHECK(WrapInterlinear(words, aligned, exact).size() == 1);
    auto wrapped = WrapInterlinear(words, aligned, exact - 1);
    REQUIRE(wrapped.size() == 2);
    CHECK(wrapped[0].end == 1);
    CHECK(wrapped[1].first == 1);
    CHECK(wrapped[0].columns.front() == full[0].columns.front());
    CHECK(wrapped[1].columns.front() == full[0].columns.back());
    REQUIRE(words[0].morphemes.size() == 2);
    REQUIRE(words[0].morphemes[1].size() == 2);
    CHECK(words[0].morphemes[1][1].source.begin == 4);
    CHECK(std::get<CFormattedField>(mixed[3]).source.field->pmkr() == freeText);
    CHECK(std::get<CFormattedField>(mixed[4]).source.field->pmkr() == freeText);
    CHECK(std::get<CFormattedBundle>(mixed[6]).size() == 1);
    CHECK(std::get<CFormattedField>(mixed[7]).source.field == first->pfldLast());

    auto top = first->pfldFirstWithMarker(line);
    auto lower = first->pfldFirstWithMarker(parts);
    auto translation = first->pfldFirstWithMarker(freeText);
    auto selected = formatter.FormatSelection(CRecPos(0, lower, first), CRecPos(0, translation, first));
    REQUIRE(selected.size() == 1);
    const auto& selectedWords = std::get<CFormattedBundle>(selected.front());
    REQUIRE(selectedWords.size() == 2);
    CHECK(selectedWords[0].tiers.empty());
    CHECK(selectedWords[0].morphemes.size() == 2);

    auto partial = formatter.FormatSelection(CRecPos(2, top, first), CRecPos(0, first->pfldLast(), first));
    REQUIRE(partial.size() == 7);
    CHECK(std::get<CFormattedField>(partial.front()).source.begin == 2);
    CHECK(std::get<CFormattedBundle>(partial.back()).size() == 1);
    CMarkerSubSet onlyGloss(markers, FALSE);
    onlyGloss.Include(gloss, TRUE);
    auto glosses = CRecordFormatter(processes, &onlyGloss).Format(*first);
    REQUIRE(glosses.size() == 2);
    const auto& glossWords = std::get<CFormattedBundle>(glosses.front());
    REQUIRE(glossWords.size() == 2);
    CHECK(glossWords.front().tiers.empty());
    REQUIRE(glossWords.front().morphemes.size() == 2);
    REQUIRE(glossWords.front().morphemes.front().size() == 1);
    CHECK(glossWords.front().morphemes.front().front().source.field->pmkr() == gloss);


    for (bool filtered : {false, true})
    {
        CMarkerSubSet subset(markers, !filtered);
        if (filtered)
            for (auto m = markers->pmkrFirst(); m; m = markers->pmkrNext(m))
                if (m != parts) subset.Include(m, TRUE);
        std::ostringstream data;
        {
            XML_ostream xml(data, markers, "garden", TRUE, "", "");
            index->WriteElements(xml, type, nullptr, subset, FALSE, FALSE, FALSE);
        }
        std::string expected =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<garden>\n"
            "<entryGroup>\n<entry>bloom</entry>\n<comment>spring</comment>\n"
            "<line>buds</line>\n";
        if (!filtered) expected += "<parts>bud</parts>\n";
        expected += "<sense>BUD</sense>\n";
        if (!filtered) expected += "<parts>-s</parts>\n";
        expected += "<sense>PL</sense>\n<line>open</line>\n";
        if (!filtered) expected += "<parts>open</parts>\n";
        expected += "<sense>OPEN</sense>\n<translation>Flowers unfold.</translation>\n"
                    "<translation>Blossoms appear.</translation>\n<comment>summer</comment>\n"
                    "<line>grow</line>\n";
        if (!filtered) expected += "<parts>grow</parts>\n";
        expected += "<sense>GROW</sense>\n<comment>end of season</comment>\n</entryGroup>\n\n"
                    "<entryGroup>\n<entry>soil</entry>\n</entryGroup>\n</garden>\n";
        CHECK(data.str() == expected);
    }
}


TEST_CASE_FIXTURE(DictionaryProject, "DOCX formatting settings survive reopening a database type")
{
    const auto path = folder / "Print.prj";
    std::ofstream(path) << "\\+ShProjectSettings\n\\AutoWrap\n\\-ShProjectSettings\n";
    auto& project = CShwApp_Test::Project(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    auto type = project->ptypset()->ptypNew("Print", "entry");
    auto profile = CFormattingProfile::PaperExample();
    profile.breakdown = "pieces";
    profile.translation = "english";
    profile.wordGapTwips = 90;
    auto process = new CDocxExport("Print document", type->pexpset());
    type->pexpset()->Add(process);
    process->SetSettings(profile, 8640);
    type->pexpset()->Add(new CDocxExport("Another document", type->pexpset()));
    process->SelectForClipboard();
    REQUIRE(type->bWriteProperties((folder / "Print.typ").u8string().c_str(), TRUE));
    CShwApp_Test::ResetProject(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    CNoteList notes;
    auto proxy = project->ptypset()->ptrxSearch("Print");
    REQUIRE(proxy);
    auto restored = proxy->ptyp(notes);
    REQUIRE(restored);
    auto docx = restored->pexpset()->pexpSearch("Print document");
    REQUIRE(docx);
    CHECK(std::string(docx->pszType()) == "DOCX");
    auto selected = CDocxExport::ClipboardProcess(*restored->pexpset());
    REQUIRE(selected == docx);
    CHECK(selected->IsClipboard());
    CHECK(selected->Width() == 8640);
    auto other = static_cast<CDocxExport*>(restored->pexpset()->pexpSearch("Another document"));
    REQUIRE(other);
    CHECK_FALSE(other->IsClipboard());
    CHECK(other->Settings().breakdown == "mb");
    auto saved = selected->Settings();
    CHECK(saved.breakdown == "pieces");
    CHECK(saved.translation == "english");
    CHECK(saved.wordGapTwips == 90);
    CHECK(saved.numberPlaceholder);
}


TEST_CASE_FIXTURE(DictionaryProject, "Formatting settings infer roles from interlinear processes and field names")
{
    const auto path = folder / "Roles.prj";
    std::ofstream(path) << "\\+ShProjectSettings\n\\AutoWrap\n\\-ShProjectSettings\n";
    auto& project = CShwApp_Test::Project(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    auto type = project->ptypset()->ptypNew("Roles", "entry");
    auto markers = type->pmkrset();
    auto text = markers->pmkrSearch_AddIfNew("line", type->pmkrRecord(), "Original Text");
    auto parts = markers->pmkrSearch_AddIfNew("pieces", text, "Morphemes");
    auto gloss = markers->pmkrSearch_AddIfNew("meaning", text, "Morpheme Glosses");
    auto pos = markers->pmkrSearch_AddIfNew("class", text, "Part-of-Speech");
    auto ordinary = markers->pmkrSearch_AddIfNew("mb", type->pmkrRecord(), "Ordinary field");
    markers->pmkrSearch_AddIfNew("exampleid", type->pmkrRecord(), "Example Reference");
    markers->pmkrSearch_AddIfNew("sentence", text, "Free Translation");
    auto processes = type->pintprclst();
    for (auto target : {parts, gloss, pos})
    {
        auto lookup = new CLookupProc(processes, FALSE);
        lookup->SetMarkers(text, target);
        processes->Add(lookup);
    }
    markers->SetInterlinear(processes);
    CHECK_FALSE(ordinary->bInterlinear());
    CFormattingProfile settings;
    settings.InferDefaultRoles(*type);
    CHECK(settings.text == "line");
    CHECK(settings.breakdown == "pieces");
    CHECK(settings.gloss == "meaning");
    CHECK(settings.partOfSpeech == "class");
    CHECK(settings.reference == "exampleid");
    CHECK(settings.translation == "sentence");

    // The parse process also identifies fields with names that convey no role.
    auto parseSource = markers->pmkrSearch_AddIfNew("source", text, "A");
    auto parseTarget = markers->pmkrSearch_AddIfNew("target", text, "B");
    auto parser = new CLookupProc(processes, TRUE);
    parser->SetMarkers(parseSource, parseTarget);
    processes->Add(parser);
    CFormattingProfile parsed;
    parsed.InferDefaultRoles(*type);
    CHECK(parsed.text == "source");
    CHECK(parsed.breakdown == "target");
    settings.gloss.Empty();
    settings.InferDefaultRoles(*type);
    CHECK(settings.text == "line");
    CHECK(settings.breakdown == "pieces");
    CHECK(settings.gloss.IsEmpty());
    CHECK(settings.partOfSpeech == "class");
}


TEST_CASE_FIXTURE(DictionaryProject, "Formatting settings dialog saves variations and leaves cancelled edits alone")
{
    const auto path = folder / "Profiles.prj";
    std::ofstream(path) << "\\+ShProjectSettings\n\\AutoWrap\n\\-ShProjectSettings\n";
    auto& project = CShwApp_Test::Project(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    auto type = project->ptypset()->ptypNew("Profiles", "entry");
    auto processes = type->pintprclst();
    auto text = type->pmkrset()->pmkrSearch_AddIfNew("tx");
    for (auto tag : {"roman", "mb", "ge", "ps", "wge", "ipa", "tone"})
    {
        auto lookup = new CLookupProc(processes, std::string(tag) == "mb");
        lookup->SetMarkers(text, type->pmkrset()->pmkrSearch_AddIfNew(tag));
        processes->Add(lookup);
    }
    type->pmkrset()->pmkrSearch_AddIfNew("note");
    type->pmkrset()->pmkrSearch_AddIfNew("ref");
    type->pmkrset()->pmkrSearch_AddIfNew("ft");
    type->pmkrset()->SetInterlinear(processes);
    REQUIRE(InitializeDialogResources());
    auto complete = new CDocxExport("Complete text", type->pexpset());
    auto article = new CDocxExport("Article", type->pexpset());
    type->pexpset()->Add(complete);
    type->pexpset()->Add(article);
    article->SetSettings(CFormattingProfile::PaperExample(), 9360);
    complete->SelectForClipboard();
    FormattingDialog settings(*type, &frame, nullptr);
    REQUIRE(settings.Create(IDD_FORMATTED_SETTINGS, &frame));
    CHECK_FALSE(settings.IsWindowVisible());
    auto tiers = static_cast<CListCtrl*>(settings.GetDlgItem(IDC_FMT_TIERS));
    REQUIRE(tiers->GetItemCount() > 8);
    CHECK(tiers->GetItemText(1, 0) == _T("roman"));
    CHECK(tiers->GetItemText(0, 3) == _T("Text"));
    CHECK(tiers->GetItemText(2, 3) == _T("Morpheme Breaks"));
    CHECK(tiers->GetItemText(4, 3) == _T("Part of Speech"));
    CHECK_FALSE(tiers->GetItemText(1, 2).IsEmpty());
    auto list = static_cast<CComboBox*>(settings.GetDlgItem(IDC_FMT_PROCESS));
    REQUIRE(list->GetCount() == 2);
    list->SetCurSel(list->FindStringExact(-1, _T("Article")));
    settings.SendMessage(WM_COMMAND, MAKEWPARAM(IDC_FMT_PROCESS, CBN_SELCHANGE),
                         reinterpret_cast<LPARAM>(list->GetSafeHwnd()));
    CHECK(settings.IsDlgButtonChecked(IDC_FMT_NUMBER) == BST_CHECKED);
    LVFINDINFO findExampleField{};
    findExampleField.flags = LVFI_STRING;
    findExampleField.psz = _T("ref");
    const int referenceRow = tiers->FindItem(&findExampleField);
    REQUIRE(referenceRow >= 8);
    CHECK(tiers->GetItemText(referenceRow, 3) == _T("Reference"));
    CHECK_FALSE(tiers->GetCheck(referenceRow));
    tiers->SetItemState(referenceRow, LVIS_SELECTED, LVIS_SELECTED);
    auto exampleRole = static_cast<CComboBox*>(settings.GetDlgItem(IDC_FMT_ROLE));
    CHECK(exampleRole->GetCurSel() == exampleRole->FindStringExact(-1, _T("Reference")));
    CHECK_FALSE(settings.GetDlgItem(IDC_FMT_REFPLACE)->IsWindowEnabled());
    tiers->SetCheck(referenceRow, TRUE);
    CHECK(settings.GetDlgItem(IDC_FMT_REFPLACE)->IsWindowEnabled());
    tiers->SetCheck(referenceRow, FALSE);
    CHECK_FALSE(settings.GetDlgItem(IDC_FMT_REFPLACE)->IsWindowEnabled());
    findExampleField.psz = _T("ft");
    const int translationRow = tiers->FindItem(&findExampleField);
    REQUIRE(translationRow >= 8);
    CHECK(tiers->GetItemText(translationRow, 3) == _T("Free translation"));
    CHECK(tiers->GetCheck(translationRow));
    tiers->SetItemState(translationRow, LVIS_SELECTED, LVIS_SELECTED);
    CHECK(exampleRole->GetCurSel() == exampleRole->FindStringExact(-1, _T("Free translation")));
    CHECK(settings.GetDlgItem(IDC_FMT_QUOTES)->IsWindowEnabled());
    tiers->SetCheck(translationRow, FALSE);
    CHECK_FALSE(settings.GetDlgItem(IDC_FMT_QUOTES)->IsWindowEnabled());
    tiers->SetCheck(translationRow, TRUE);
    CHECK(settings.GetDlgItem(IDC_FMT_QUOTES)->IsWindowEnabled());
    CHECK_FALSE(tiers->GetCheck(0));
    CHECK_FALSE(tiers->GetCheck(4));
    CHECK(tiers->GetCheck(2));
    LVFINDINFO findNote{};
    findNote.flags = LVFI_STRING;
    findNote.psz = _T("note");
    int noteRow = tiers->FindItem(&findNote);
    REQUIRE(noteRow >= 8);
    CHECK(tiers->GetItemText(noteRow, 3) == _T("Other"));
    CHECK(tiers->GetCheck(noteRow));
    tiers->SetCheck(noteRow, FALSE);
    tiers->SetItemState(noteRow, LVIS_SELECTED, LVIS_SELECTED);
    CHECK(settings.GetDlgItem(IDC_FMT_ROLE)->IsWindowEnabled());
    auto roleChoice = static_cast<CComboBox*>(settings.GetDlgItem(IDC_FMT_ROLE));
    CHECK(roleChoice->GetCount() == 3);
    CHECK(roleChoice->GetCurSel() == 0);
    CHECK_FALSE(settings.GetDlgItem(IDC_FMT_UP)->IsWindowEnabled());
    tiers->SetCheck(4, TRUE);
    tiers->SetCheck(2, FALSE);
    tiers->SetItemState(4, LVIS_SELECTED, LVIS_SELECTED);
    settings.GetDlgItem(IDC_FMT_UP)->SendMessage(BM_CLICK);
    CHECK(tiers->GetItemText(3, 0) == _T("ps"));
    settings.GetDlgItem(IDC_FMT_ITALIC)->SendMessage(BM_CLICK);
    settings.GetDlgItem(IDC_FMT_MORPHS)->SendMessage(CB_SETCURSEL, 1);
    settings.SetDlgItemText(IDC_FMT_WIDTH, _T("5"));
    settings.CheckDlgButton(IDC_FMT_ATTRIB, BST_CHECKED);
    REQUIRE(settings.SaveSettings());
    settings.DestroyWindow();
    CHECK(article->Width() == 7200);
    CHECK(CDocxExport::ClipboardProcess(*type->pexpset()) == article);
    CHECK(article->Settings().trailingAttribution);
    CHECK(article->Settings().excludedMarkers == "ref note");
    CHECK_FALSE(complete->Settings().trailingAttribution);

    FormattingDialog reopened(*type, &frame, nullptr);
    REQUIRE(reopened.Create(IDD_FORMATTED_SETTINGS, &frame));
    CHECK(reopened.IsDlgButtonChecked(IDC_FMT_ATTRIB) == BST_CHECKED);
    tiers = static_cast<CListCtrl*>(reopened.GetDlgItem(IDC_FMT_TIERS));
    REQUIRE(tiers->GetItemCount() > 8);
    CHECK(tiers->GetItemText(3, 0) == _T("ps"));
    noteRow = tiers->FindItem(&findNote);
    REQUIRE(noteRow >= 8);
    CHECK_FALSE(tiers->GetCheck(noteRow));
    CHECK(tiers->GetCheck(3));
    CHECK_FALSE(tiers->GetCheck(2));
    tiers->SetItemState(3, LVIS_SELECTED, LVIS_SELECTED);
    CHECK(reopened.IsDlgButtonChecked(IDC_FMT_ITALIC) == BST_CHECKED);
    reopened.GetDlgItem(IDC_FMT_DOWN)->SendMessage(BM_CLICK);
    CHECK(tiers->GetItemText(4, 0) == _T("ps"));
    CHECK(reopened.GetDlgItem(IDC_FMT_MORPHS)->SendMessage(CB_GETCURSEL) == 1);
    reopened.SetDlgItemText(IDC_FMT_WIDTH, _T("4"));
    reopened.DestroyWindow();
    CHECK(article->Width() == 7200);
    CHECK(article->Settings().TierRank("ps") == 3);
    Str8 exportName("Complete text");
    auto exportOptions = complete->Settings();
    int exportWidth = complete->Width();
    FormattingDialog exportSettings(*type, &frame, &exportOptions, &exportWidth, &exportName);
    REQUIRE(exportSettings.Create(IDD_FORMATTED_SETTINGS, &frame));
    CHECK(exportSettings.GetDlgItem(IDC_FMT_WIDTH)->IsWindowEnabled());
    CHECK_FALSE(exportSettings.GetDlgItem(IDC_FMT_PROCESS)->IsWindowEnabled());
    auto allFields = static_cast<CListCtrl*>(exportSettings.GetDlgItem(IDC_FMT_TIERS));
    exportSettings.GetDlgItem(IDC_FMT_EXCLUDE_ALL)->SendMessage(BM_CLICK);
    for (int row = 0; row < allFields->GetItemCount(); ++row)
        CHECK_FALSE(allFields->GetCheck(row));
    exportSettings.GetDlgItem(IDC_FMT_INCLUDE_ALL)->SendMessage(BM_CLICK);
    for (int row = 0; row < allFields->GetItemCount(); ++row)
        CHECK(allFields->GetCheck(row));
    auto newRole = static_cast<CComboBox*>(exportSettings.GetDlgItem(IDC_FMT_ROLE));
    auto assignRole = [&](const wchar_t* marker, LPCTSTR role) {
        LVFINDINFO find{};
        find.flags = LVFI_STRING;
        find.psz = marker;
        int row = allFields->FindItem(&find);
        REQUIRE(row >= 8);
        allFields->SetItemState(row, LVIS_SELECTED, LVIS_SELECTED);
        int choice = newRole->FindStringExact(-1, role);
        REQUIRE(choice >= 0);
        newRole->SetCurSel(choice);
        exportSettings.SendMessage(WM_COMMAND, MAKEWPARAM(IDC_FMT_ROLE, CBN_SELCHANGE),
                                  reinterpret_cast<LPARAM>(newRole->GetSafeHwnd()));
        CHECK(allFields->GetItemText(row, 3) == role);
    };
    assignRole(_T("note"), _T("Reference"));
    CHECK(allFields->GetItemText(referenceRow, 3) == _T("Other"));
    assignRole(_T("ref"), _T("Free translation"));
    CHECK(allFields->GetItemText(translationRow, 3) == _T("Other"));
    exportSettings.CheckDlgButton(IDC_FMT_ATTRIB, BST_CHECKED);
    exportSettings.SetDlgItemText(IDC_FMT_WIDTH, _T("4.5"));
    REQUIRE(exportSettings.SaveSettings());
    exportSettings.DestroyWindow();
    CHECK(exportOptions.trailingAttribution);
    CHECK(exportOptions.reference == "note");
    CHECK(exportOptions.translation == "ref");
    CHECK(exportOptions.excludedMarkers.IsEmpty());
    CHECK(exportWidth == 6480);
    CHECK(complete->Width() == 9360);
    CHECK_FALSE(complete->Settings().trailingAttribution);
    CHECK(CDocxExport::ClipboardProcess(*type->pexpset()) == article);
}


namespace {
std::string ReadDocxXml(const fs::path& path, const wchar_t* partPath = L"/word/document.xml")
{
    CComPtr<IOpcFactory> factory;
    CComPtr<IStream> file, content;
    CComPtr<IOpcPackage> package;
    CComPtr<IOpcPartSet> parts;
    CComPtr<IOpcPartUri> uri;
    CComPtr<IOpcPart> part;
    REQUIRE(SUCCEEDED(factory.CoCreateInstance(__uuidof(OpcFactory))));
    REQUIRE(SUCCEEDED(factory->CreateStreamOnFile(path.c_str(), OPC_STREAM_IO_READ, nullptr,
                                                  FILE_ATTRIBUTE_NORMAL, &file)));
    REQUIRE(SUCCEEDED(factory->ReadPackageFromStream(file, OPC_READ_DEFAULT, &package)));
    REQUIRE(SUCCEEDED(factory->CreatePartUri(partPath, &uri)));
    REQUIRE(SUCCEEDED(package->GetPartSet(&parts)));
    REQUIRE(SUCCEEDED(parts->GetPart(uri, &part)));
    REQUIRE(SUCCEEDED(part->GetContentStream(&content)));
    STATSTG info{};
    REQUIRE(SUCCEEDED(content->Stat(&info, STATFLAG_NONAME)));
    std::string xml(info.cbSize.LowPart, '\0');
    REQUIRE(content->Read(xml.data(), info.cbSize.LowPart, nullptr) == S_OK);
    return xml;
}

std::string DocxStyleReference(const std::string& styles, const std::string& name, bool paragraph = true)
{
    const auto nameAt = styles.find("<w:name w:val=\"" + name + "\"/>");
    REQUIRE(nameAt != std::string::npos);
    const auto start = styles.rfind("<w:style ", nameAt);
    REQUIRE(start != std::string::npos);
    const auto type = paragraph ? "w:type=\"paragraph\"" : "w:type=\"character\"";
    REQUIRE(styles.find(type, start) < nameAt);
    const std::string idPrefix = "w:styleId=\"";
    const auto idAt = styles.find(idPrefix, start);
    REQUIRE(idAt < nameAt);
    const auto first = idAt + idPrefix.size();
    const auto id = styles.substr(first, styles.find('"', first) - first);
    return std::string(paragraph ? "<w:pStyle w:val=\"" : "<w:rStyle w:val=\"") + id + "\"/>";
}
}

TEST_CASE_FIXTURE(DictionaryProject, "DOCX export respects scope, index order and safe replacement")
{
    REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
    const auto path = folder / "Weather.prj";
    std::ofstream(path) << "\\+ShProjectSettings\n\\AutoWrap\n\\-ShProjectSettings\n";
    auto& project = CShwApp_Test::Project(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    auto type = project->ptypset()->ptypNew("Weather", "head");
    auto key = type->pmkrset()->pmkrSearch_AddIfNew("sort");
    CIndexSet indices(type, 80, FALSE);
    // Add all records in their intended file order before constructing the sorted window.
    auto another = new CRecord(new CField(type->pmkrRecord(), "cave"));
    another->Add(new CField(key, "delta"));
    indices.AddRecord(another);
    auto a = new CRecord(new CField(type->pmkrRecord(), "cloud"));
    a->Add(new CField(key, "zulu"));
    indices.AddRecord(a);

    auto b = new CRecord(new CField(type->pmkrRecord(), "snow"));
    b->Add(new CField(key, "alpha"));
    indices.AddRecord(b);
    auto c = new CRecord(new CField(type->pmkrRecord(), "wind"));
    c->Add(new CField(key, "bravo"));
    indices.AddRecord(c);
    CMarkerRefList secondary;
    CIndexPtr window = indices.pindFind_AddIfNew(key, key->plng()->psrtDefault(), &secondary, 100, FALSE);
    REQUIRE(window->lNumRecEls() == 4);
    REQUIRE(window->prelFirst()->prec() == b);
    const auto database = folder / "weather.txt";
    const auto output = folder / L"sample-\u00e9.docx";
    std::ofstream(database) << "unchanged";
    CDocxExport process("Weather output", type->pexpset());
    using Scope = CDocxExport::Scope;
    auto save = [&](Scope scope) {
        return process.Save(window, window->prelFirst(), scope, database.c_str(), output.c_str());
    };
    REQUIRE(save(Scope::Record));
    auto single = ReadDocxXml(output);
    CHECK(single.find("snow") != std::string::npos);
    CHECK(single.find("cloud") == std::string::npos);
    REQUIRE(save(Scope::Window));
    auto ordered = ReadDocxXml(output);
    CHECK(single.find("wind") == std::string::npos);
    CHECK(ordered.find("wind") < ordered.find("cloud"));
    CHECK(ordered.find("wind") != std::string::npos);
    CHECK(ordered.find("snow") < ordered.find("wind"));
    REQUIRE(save(Scope::Database));
    auto all = ReadDocxXml(output);
    CHECK(all.find("cave") < all.find("cloud"));
    CHECK(all.find("cloud") < all.find("snow"));
    CHECK(all.find("wind") != std::string::npos);
    CHECK_FALSE(process.Save(window, nullptr, Scope::Record, database.c_str(), output.c_str()));
    CHECK_FALSE(process.Save(window, nullptr, Scope::Database, output.c_str(), output.c_str()));
    HANDLE lock = CreateFileW(output.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    REQUIRE(lock != INVALID_HANDLE_VALUE);
    CHECK_FALSE(save(Scope::Record));
    CloseHandle(lock);
    CHECK(ReadDocxXml(output) == all);
    for (auto& file : fs::directory_iterator(folder))
        CHECK(file.path().extension() != ".tmp");

    const auto table = folder / "Weather.cct";
    std::ofstream(table) << "begin >\n'snow' > 'SNOW-CC'\n"
                            "'sort' > 'changedfield'\n";
    auto loadProcess = [&](const fs::path& cct, bool dividers = false) {
        std::string properties = "\\+expDocx With CC\n";
        if (!cct.empty()) properties += "\\cctFile " + cct.u8string() + "\n";
        if (dividers) properties += "\\AddAlphDiv\n";
        std::istringstream options(properties + "\\-expDocx\n");
        CNoteList notes;
        Object_istream input(options, notes);
        CExportProcess* loaded = nullptr;
        REQUIRE(CDocxExport::Read(input, type->pexpset(), &loaded));
        return std::unique_ptr<CDocxExport>(static_cast<CDocxExport*>(loaded));
    };
    auto changed = loadProcess(table);
    CFormattingProfile settings;
    settings.excludedMarkers = "sort";
    changed->SetSettings(settings, 9360);
    REQUIRE(changed->Save(window, window->prelFirst(), Scope::Window, database.c_str(), output.c_str()));
    const auto ccOutput = ReadDocxXml(output);
    CHECK(ccOutput.find("SNOW-CC") != std::string::npos);
    CHECK(ccOutput.find("alpha") != std::string::npos);
    CHECK(ccOutput.find("SNOW-CC") < ccOutput.find("wind"));
    CHECK(ccOutput.find("wind") < ccOutput.find("cloud"));
    CHECK(type->pmkrset()->pmkrSearch("changedfield") == nullptr);
    CHECK(b->pfldFirst()->sContents() == "snow");
    CHECK(b->pfldLast()->pmkr() == key);
    REQUIRE(changed->Save(window, window->prelFirst(), Scope::Record, database.c_str(), output.c_str()));
    const auto singleCC = ReadDocxXml(output);
    CHECK(singleCC.find("SNOW-CC") != std::string::npos);
    CHECK(singleCC.find("cloud") == std::string::npos);
    auto missing = loadProcess(folder / "Missing.cct");
    Str8 error;
    CHECK_FALSE(missing->Save(window, window->prelFirst(), Scope::Record, database.c_str(), output.c_str(), &error));
    CHECK_FALSE(error.IsEmpty());
    CHECK(ReadDocxXml(output) == singleCC);

    auto headings = loadProcess(fs::path(), true);
    REQUIRE(headings->Save(window, window->prelFirst(), Scope::Database, database.c_str(), output.c_str()));
    auto divided = ReadDocxXml(output);
    const std::string dividerStyle = "<w:pStyle w:val=\"AlphabeticDivider\"/>";
    auto firstHeading = divided.find(dividerStyle);
    REQUIRE(firstHeading != std::string::npos);
    CHECK(firstHeading < divided.find("cave"));
    const auto secondHeading = divided.find(dividerStyle, firstHeading + 1);
    REQUIRE(secondHeading != std::string::npos);
    CHECK(divided.find("cloud") < secondHeading);
    CHECK(secondHeading < divided.find("snow"));
    const auto thirdHeading = divided.find(dividerStyle, secondHeading + 1);
    REQUIRE(thirdHeading != std::string::npos);
    CHECK(thirdHeading < divided.find("wind"));
    CHECK(divided.find(dividerStyle, thirdHeading + 1) == std::string::npos);
    CHECK(ReadDocxXml(output, L"/word/styles.xml").find("Tbx Alphabetic Divider") != std::string::npos);
    REQUIRE(headings->Save(window, window->prelFirst(), Scope::Record, database.c_str(), output.c_str()));
    CHECK(ReadDocxXml(output).find(dividerStyle) == std::string::npos);

    auto ccHeadings = loadProcess(table, true);
    REQUIRE(ccHeadings->Save(window, window->prelFirst(), Scope::Database, database.c_str(), output.c_str()));
    auto ccDivided = ReadDocxXml(output);
    CHECK(ccDivided.find(dividerStyle) < ccDivided.find("cave"));
    CHECK(ccDivided.find("SNOW-CC") != std::string::npos);
    const auto snowHeading = ccDivided.find(dividerStyle, ccDivided.find("cloud"));
    REQUIRE(snowHeading != std::string::npos);
    CHECK(snowHeading < ccDivided.find("SNOW-CC"));
    CHECK(ccDivided.find("zzzAlphDiv") == std::string::npos);
    CHECK(type->pmkrset()->pmkrSearch("zzzAlphDiv") == nullptr);
    for (auto& file : fs::directory_iterator(folder))
        CHECK(file.path().extension() != ".cc");

}


TEST_CASE_FIXTURE(DictionaryProject, "DOCX export preserves named styles, merged words and repeated translations")
{
    REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
    auto path = folder / "Garden.prj";
    std::ofstream(path) << "\\+ShProjectSettings\n\\AutoWrap\n\\-ShProjectSettings\n";
    auto& project = CShwApp_Test::Project(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    auto type = project->ptypset()->ptypNew("Garden", "entry");
    auto marker = [&](const char* tag, const char* name) {
        return type->pmkrset()->pmkrSearch_AddIfNew(tag, type->pmkrRecord(), name);
    };
    auto text = marker("line", "Original");
    auto parts = marker("parts", "Breakdown");
    auto gloss = marker("sense", "Gloss");
    auto pos = marker("ps", "Category");
    auto translation = marker("meaning", "Translation");
    auto emphasis = marker("em", "Emphasis");
    CMarker_Test::SetCharacterStyle(emphasis);
    auto processes = type->pintprclst();
    auto parse = new CLookupProc(processes, TRUE);
    parse->SetMarkers(text, parts);
    processes->Add(parse);
    auto lookup = new CLookupProc(processes, FALSE);
    lookup->SetMarkers(parts, gloss);
    processes->Add(lookup);
    auto classify = new CLookupProc(processes, FALSE);
    classify->SetMarkers(parts, pos);
    processes->Add(classify);
    type->pmkrset()->SetInterlinear(processes);
    auto p = CFormattingProfile::PaperExample();
    p.text = "line";
    p.breakdown = "parts";
    p.gloss = "sense";
    p.translation = "meaning";
    p.hideText = false;
    p.hidePartOfSpeech = false;
    p.alignMorphemes = true;
    auto process = new CDocxExport("Examples", type->pexpset());
    type->pexpset()->Add(process);
    process->SetSettings(p, 8640);
    CIndexSet indices(type, 80, FALSE);
    auto entry = new CRecord(new CField(type->pmkrRecord(), "bloom"));
    entry->Add(new CField(marker("definition", "Definition"), "To open into |em{flower}."));
    entry->Add(new CField(text,  "Buds    open."));
    entry->Add(new CField(parts, "bud -s  open"));
    entry->Add(new CField(gloss, "BUD PL  OPEN"));
    entry->Add(new CField(pos,   "N   PL  VERB"));
    entry->Add(new CField(translation, "The buds open."));
    entry->Add(new CField(translation, "Blossoms appear."));
    entry->Add(new CField(marker("note", "Note"), u8"Compare caf\u00e9 & garden <spring>."));
    entry->Add(new CField(emphasis, "Also in spring."));
    indices.AddRecord(entry);
    auto output = folder / "Garden.docx";
    REQUIRE(process->Save(indices.pindRecordOwner(), nullptr,
        CDocxExport::Scope::Database, path.c_str(), output.c_str()));
    auto xml = ReadDocxXml(output);
    CHECK(xml.find("<w:tblLayout w:type=\"fixed\"") != std::string::npos);
    CHECK(xml.find("VERB") != std::string::npos);
    CHECK(xml.find("<w:gridSpan w:val=\"2\"") != std::string::npos);
    CHECK(xml.find("The buds open.") < xml.find("Blossoms appear."));
    CHECK(xml.find("Blossoms appear.") != std::string::npos);
    CHECK(xml.find(u8"caf\u00e9 &amp; garden &lt;spring&gt;") != std::string::npos);
    auto styles = ReadDocxXml(output, L"/word/styles.xml");
    for (const char* name : {"Tbx Original", "Tbx Breakdown", "Tbx Gloss", "Tbx Category",
                             "Tbx Translation", "Tbx Definition", "Tbx Example Number"})
        CHECK(xml.find(DocxStyleReference(styles, name)) != std::string::npos);
    const auto emphasisStyle = DocxStyleReference(styles, "Tbx Emphasis", false);
    CHECK(xml.find(emphasisStyle) < xml.find(">flower<"));
    CHECK(xml.find(emphasisStyle, xml.find(">flower<")) < xml.find(">Also in spring.<"));
    CHECK(styles.find("ExampleTx") == std::string::npos);
    CHECK(styles.find("ExampleGe") == std::string::npos);
    auto rich = FormatClipboard(CRecordFormatter(processes, nullptr, p).Format(*entry), p, 8640).rtf;
    for (const char* name : {"Tbx Original;", "Tbx Gloss;", "Tbx Emphasis;", "Tbx Example Number;"})
        CHECK(rich.find(name) != std::string::npos);
    const auto originalAt = rich.find("Tbx Original;");
    const auto emphasisAt = rich.find("Tbx Emphasis;");
    REQUIRE(originalAt != std::string::npos);
    REQUIRE(emphasisAt != std::string::npos);
    CHECK(rich.compare(rich.rfind('{', originalAt), 3, "{\\s") == 0);
    CHECK(rich.compare(rich.rfind('{', emphasisAt), 6, "{\\*\\cs") == 0);
    CHECK(rich.find("ExampleTx;") == std::string::npos);

    const auto cct = folder / "Interlinear.cct";
    std::ofstream(cct) << "begin >\n'Buds' > 'Kids'\n'bud' > 'kid'\n'BUD' > 'KID'\n";
    std::istringstream ccOptions("\\+expDocx Interlinear CC\n\\cctFile " +
                                 cct.u8string() + "\n\\-expDocx\n");
    CNoteList ccNotes;
    Object_istream ccInput(ccOptions, ccNotes);
    CExportProcess* ccExport = nullptr;
    REQUIRE(CDocxExport::Read(ccInput, type->pexpset(), &ccExport));
    std::unique_ptr<CDocxExport> ccProcess(static_cast<CDocxExport*>(ccExport));
    ccProcess->SetSettings(p, 8640);
    const auto ccFile = folder / "GardenCC.docx";
    REQUIRE(ccProcess->Save(indices.pindRecordOwner(), nullptr, CDocxExport::Scope::Database,
                            path.c_str(), ccFile.c_str()));
    auto ccXml = ReadDocxXml(ccFile);
    CHECK(ccXml.find("<w:tblLayout w:type=\"fixed\"") != std::string::npos);
    CHECK(ccXml.find("Kids") != std::string::npos);
    CHECK(ccXml.find("KID") != std::string::npos);
    CHECK(entry->pfldFirstWithMarker(text)->sContents() == "Buds    open.");

    auto exportRows = [&](CFormattingProfile::PosOrder order, bool separate) {
        p.posOrder = order;
        p.alignMorphemes = separate;
        process->SetSettings(p, 8640);
        REQUIRE(process->Save(indices.pindRecordOwner(), nullptr,
            CDocxExport::Scope::Database, path.c_str(), output.c_str()));
        return ReadDocxXml(output);
    };
    auto merged = exportRows(CFormattingProfile::PosOrder::AboveGloss, false);
    CHECK(merged.find("<w:gridSpan") == std::string::npos);
    auto mergedStyles = ReadDocxXml(output, L"/word/styles.xml");
    CHECK(merged.find(DocxStyleReference(mergedStyles, "Tbx Category")) <
          merged.find(DocxStyleReference(mergedStyles, "Tbx Gloss")));
    CHECK(merged.find(">-PL</w:t>") != std::string::npos);
    CHECK(merged.find(">--s</w:t>") == std::string::npos);
    auto separate = exportRows(CFormattingProfile::PosOrder::BelowGloss, true);
    auto separateStyles = ReadDocxXml(output, L"/word/styles.xml");
    CHECK(separate.find(DocxStyleReference(separateStyles, "Tbx Gloss")) <
          separate.find(DocxStyleReference(separateStyles, "Tbx Category")));
    CHECK(separate.find("<w:gridSpan") != std::string::npos);
    CHECK(separate.find(">-PL</w:t>") == std::string::npos);

    // Exercise the same exporter with different fonts and competing tier widths.
    CFontDef title("Cambria", 15, TRUE), original("Arial", 14, TRUE);
    CFontDef morph("Times New Roman", 12, TRUE), category("Cambria", 11, TRUE);
    title.plf()->lfWeight = original.plf()->lfWeight = FW_BOLD;
    morph.plf()->lfItalic = TRUE;
    type->pmkrRecord()->SetFont(&title);
    text->SetFont(&original);
    parts->SetFont(&morph);
    pos->SetFont(&category);
    auto stress = new CRecord(new CField(type->pmkrRecord(), "01  Interlinear spacing"));
    auto label = marker("label", "Test case");
    auto example = [&](const char* heading, const char* tx, const char* mb,
                       const char* ge, const char* ps) {
        stress->Add(new CField(label, heading));
        stress->Add(new CField(text, tx));
        stress->Add(new CField(parts, mb));
        stress->Add(new CField(gloss, ge));
        stress->Add(new CField(pos, ps));
    };
    example("Wide letters and long grammatical labels",
            "WWW     MMM       WiWi          MiMi",
            "www     mmm       wiwi          mimi",
            "WIDE    MAXIMUM   DISTRIBUTIVE  MIX",
            "N       MOD       ADV           AUXILIARY");
    // Toolbox expects corresponding words to begin at the same UTF-8 byte
    // offset. Empty slots below let one word span multiple morphemes.
    auto slots = [](const char* row) {
        std::string result;
        size_t next = 16;
        for (; *row; ++row)
        {
            if (*row == '|')
            {
                result.resize(next, ' ');
                next += 16;
            }
            else result += *row;
        }
        return result;
    };
    example("Accents, combining marks and IPA",
            slots(u8"caf\u00e9|a\u0303\u0301|t\u0361s\u02b0|\u014b\u0259\u02d0").c_str(),
            slots(u8"cafe|a|ts|nga").c_str(),
            slots(u8"COFFEE|A|TS|NGA").c_str(),
            slots(u8"N|V|C|V").c_str());
    example("Greek and Cyrillic",
            slots(u8"\u03c6\u03c9\u03c2|\u043c\u0438\u0440|\u03bd\u03b5\u03c1\u03cc|\u0448\u0438\u0440\u044c").c_str(),
            slots(u8"fos|mir|nero|shir").c_str(),
            slots(u8"LIGHT|WORLD|WATER|SPACE").c_str(),
            slots(u8"N|N|N|N").c_str());
    example("Merged words and multiple lines",
            slots(u8"Wildflowers|||bloom|where|warm|winds||move|across|wide|meadows.").c_str(),
            slots(u8"wild|-flower|-s|bloom|where|warm|wind|-s|move|across|wide|meadow|-s").c_str(),
            slots(u8"WILD|FLOWER|PL|BLOOM|WHERE|WARM|WIND|PL|MOVE|ACROSS|WIDE|MEADOW|PL").c_str(),
            slots(u8"ADJ|N|PL|V|ADV|ADJ|N|PL|V|PREP|ADJ|N|PL").c_str());
    indices.AddRecord(stress);
    output = folder / "Stress.docx";
    REQUIRE(process->Save(indices.pindRecordOwner(), nullptr,
        CDocxExport::Scope::Database, path.c_str(), output.c_str()));
    xml = ReadDocxXml(output);
    styles = ReadDocxXml(output, L"/word/styles.xml");
    CHECK(styles.find("<w:b/>") != std::string::npos);
    CHECK(styles.find("<w:i/>") != std::string::npos);
    CHECK(xml.find(u8"a\u0303\u0301") != std::string::npos);
    CHECK(xml.find("AUXILIARY") != std::string::npos);
    CHECK(xml.find(u8">t\u0361s\u02b0</w:t>") != std::string::npos);
    CHECK(xml.find(u8">\u043c\u0438\u0440</w:t>") != std::string::npos);
    CHECK(xml.find("<w:gridSpan w:val=\"3\"") != std::string::npos);
    const auto start = xml.find(">Wildflowers</w:t>");
    REQUIRE(start != std::string::npos);
    const auto last = xml.find(">meadows.</w:t>", start);
    REQUIRE(last != std::string::npos);
    CHECK(xml.find("</w:tbl>", start) < last);
}


TEST_CASE_FIXTURE(DictionaryProject, "DOCX interlinear grids follow the source language direction")
{
    REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
    auto path = folder / "Scripts.prj";
    std::ofstream(path) << "\\+ShProjectSettings\n\\AutoWrap\n\\-ShProjectSettings\n";
    std::ofstream(folder / "RTL.lng") << "\\+LanguageEncoding RTL\n\\ver 5.0\n"
                                         "\\RightToLeft\n\\UnicodeLang\n\\-LanguageEncoding\n";
    auto& project = CShwApp_Test::Project(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    auto type = project->ptypset()->ptypNew("Scripts", "entry");
    auto marker = [&](const char* name) {
        return type->pmkrset()->pmkrSearch_AddIfNew(name, type->pmkrRecord(), name);
    };
    auto rtl = project->plngset()->plngSearch("RTL");
    REQUIRE(rtl);
    CHECK(rtl->bRightToLeft());
    CDocxWriter writer;
    CFormattingProfile profile;
    auto gloss = marker("gloss");
    auto label = marker("label");
    CFontDef heading("Cambria", 13, TRUE);
    heading.plf()->lfWeight = FW_BOLD;
    label->SetFont(&heading);
    int finalWidth = 0;
    auto sample = [&](const char* name, const char* font, bool reverse,
                      const char* source, const char* translation) {
        auto script = marker(name);
        if (reverse) script->SetLanguageEnc(rtl);
        CFontDef face(font, 16, TRUE);
        script->SetFont(&face);
        CField caption(label, name), original(script, source), meanings(gloss, translation);
        CFormattedBundle words;
        std::istringstream tx(source), ge(translation);
        std::string token, meaning;
        int i = 0, j = 0;
        while (tx >> token)
        {
            REQUIRE(bool(ge >> meaning));
            auto end = i + static_cast<int>(token.size());
            auto stop = j + static_cast<int>(meaning.size());
            words.emplace_back();
            words.back().tiers.push_back(FormatField({&original, i, end}));
            words.back().tiers.push_back(FormatField({&meanings, j, stop}));
            i = end + 1;
            j = stop + 1;
        }
        writer.Append({FormatField({&caption, 0, (int)caption.GetLength()}), words}, profile);
        if (std::string(name) == "Chinese")
        {
            auto lines = WrapInterlinear(words, profile, 9360);
            REQUIRE(lines.size() == 1);
            finalWidth = lines.front().columns.back().back();
        }
    };
    sample("Devanagari", "Nirmala UI", false, u8"\u092a\u094d\u0930\u0915\u093e\u0936 \u0915\u094d\u0937\u0947\u0924\u094d\u0930 \u0935\u093f\u0926\u094d\u092f\u093e\u0932\u092f \u092e\u093f\u0924\u094d\u0930", "light field school friend");
    sample("Chinese", "Microsoft YaHei", false, u8"\u5c71 \u6cb3 \u68ee\u6797 \u661f\u661f", "mountain river forest stars");
    sample("Japanese", "Yu Gothic", false, u8"\u3055\u304f\u3089 \u96ea \u6708 \u3042\u3055\u3072", "cherry-blossom snow moon sunrise");
    sample("Korean", "Malgun Gothic", false, u8"\ud558\ub298 \ubc14\ub2e4 \ub098\ubb34 \uaf43", "sky sea tree flower");
    sample("Arabic", "Arial", true, u8"\u0627\u0644\u0634\u0645\u0633 \u0648\u0627\u0644\u0642\u0645\u0631 \u0648\u0627\u0644\u0646\u062c\u0648\u0645", "the-sun and-the-moon and-the-stars");
    sample("Hebrew", "Arial", true, u8"\u05e9\u05de\u05e9 \u05d9\u05e8\u05d7 \u05db\u05d5\u05db\u05d1\u05d9\u05dd", "sun moon stars");
    CComPtr<IStream> stream;
    REQUIRE(SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)));
    REQUIRE(writer.Write(stream) == S_OK);
    STATSTG info{};
    REQUIRE(SUCCEEDED(stream->Stat(&info, STATFLAG_NONAME)));
    REQUIRE(SUCCEEDED(stream->Seek({}, STREAM_SEEK_SET, nullptr)));
    std::string bytes(info.cbSize.LowPart, '\0');
    REQUIRE(stream->Read(bytes.data(), info.cbSize.LowPart, nullptr) == S_OK);
    auto output = folder / "Scripts.docx";
    std::ofstream(output, std::ios::binary) << bytes;
    auto xml = ReadDocxXml(output);
    auto styles = ReadDocxXml(output, L"/word/styles.xml");
    CHECK(styles.find("w:eastAsia=\"Microsoft YaHei\"") != std::string::npos);
    CHECK(styles.find("<w:szCs ") != std::string::npos);
    const auto chinese = xml.find(">Chinese<");
    REQUIRE(chinese != std::string::npos);
    const auto gridEnd = xml.find("</w:tblGrid>", chinese);
    REQUIRE(gridEnd != std::string::npos);
    const auto lastColumn = xml.rfind("<w:gridCol", gridEnd);
    REQUIRE(lastColumn != std::string::npos);
    CHECK(xml.substr(lastColumn, gridEnd - lastColumn) ==
        "<w:gridCol w:w=\"" + std::to_string(finalWidth + 80) + "\"/>");
    REQUIRE(xml.find(">Arabic<") != std::string::npos);
    CHECK(xml.find("<w:bidiVisual/>") == std::string::npos);
    CHECK(xml.find(">and-the-stars<") < xml.find(">the-sun<"));
    auto hebrew = xml.find(">Hebrew<");
    REQUIRE(hebrew != std::string::npos);
    const auto hebrewTable = xml.find("<w:tblPr>", hebrew);
    REQUIRE(hebrewTable != std::string::npos);
    CHECK(xml.find("<w:jc w:val=\"left\"/>", hebrewTable) < xml.find("</w:tblPr>", hebrewTable));
    CHECK(xml.find(">stars<", hebrew) < xml.find(">sun<", hebrew));
    CHECK(xml.find("<w:bidi/>") != std::string::npos);
    const auto sun = xml.find(">sun<", hebrew);
    REQUIRE(sun != std::string::npos);
    const auto cell = xml.rfind("<w:tc>", sun);
    REQUIRE(cell != std::string::npos);
    CHECK(xml.find("<w:jc w:val=\"right\"/>", cell) < sun);
    CHECK(xml.find("<w:bidi w:val=\"0\"/>", cell) < sun);

    // A second writing system uses its own marker and language encoding.
    // Feed real record fields through the process list, without a special
    // second-text role or manually constructing the output cells.
    auto latin = marker("tx");
    auto hebrewText = marker("script");
    hebrewText->SetLanguageEnc(rtl);
    auto breaks = marker("mb");
    auto processes = type->pintprclst();
    auto second = new CLookupProc(processes, FALSE);
    second->SetMarkers(latin, hebrewText);
    processes->Add(second);
    auto parse = new CLookupProc(processes, TRUE);
    parse->SetMarkers(latin, breaks);
    processes->Add(parse);
    type->pmkrset()->SetInterlinear(processes);
    CIndexSet indices(type, 80, FALSE);
    auto entry = new CRecord(new CField(type->pmkrRecord(), "Sky"));
    entry->Add(new CField(latin, "shemesh     yareach     kokhavim"));
    entry->Add(new CField(hebrewText, u8"\u05e9\u05de\u05e9      \u05d9\u05e8\u05d7      \u05db\u05d5\u05db\u05d1\u05d9\u05dd"));
    entry->Add(new CField(breaks, "shemesh     yareach     kokhav -im"));
    indices.AddRecord(entry);
    auto bilingual = folder / "TwoScripts.docx";
    CDocxExport process("Two scripts", type->pexpset());
    REQUIRE(process.Save(indices.pindRecordOwner(), nullptr, CDocxExport::Scope::Database,
        path.c_str(), bilingual.c_str()));
    auto document = ReadDocxXml(bilingual);
    auto first = document.find(">shemesh<");
    auto alternate = document.find(u8">\u05e9\u05de\u05e9<");
    auto moon = document.find(u8">\u05d9\u05e8\u05d7<");
    REQUIRE(moon != std::string::npos);
    CHECK(first < alternate);
    CHECK(alternate < moon);
    CHECK(document.find("<w:bidi/>", first) < alternate);
    CHECK(document.find("<w:bidiVisual/>") == std::string::npos);

    // Move an RTL tier ahead of its Latin baseline and put a morpheme
    // row between them. Only visual order changes, not the source data.
    profile.tiers = {{"script", true, true}, {"mb"}, {"tx"}};
    process.SetSettings(profile, process.Width());
    REQUIRE(process.Save(indices.pindRecordOwner(), nullptr, CDocxExport::Scope::Database,
        path.c_str(), bilingual.c_str()));
    document = ReadDocxXml(bilingual);
    auto script = document.find(u8">\u05e9\u05de\u05e9<");
    const auto orderedStyles = ReadDocxXml(bilingual, L"/word/styles.xml");
    auto mb = document.find(DocxStyleReference(orderedStyles, "Tbx mb"));
    auto tx = document.find(DocxStyleReference(orderedStyles, "Tbx tx"));
    REQUIRE(tx != std::string::npos);
    CHECK(script < mb);
    CHECK(mb < tx);
    CHECK(document.find("<w:i/>") < script);
    CHECK(document.find("<w:bidiVisual/>") == std::string::npos);
    CHECK(document.find("<w:jc w:val=\"left\"/>") < document.find("</w:tblPr>"));
    CHECK(document.find("<w:jc w:val=\"right\"/>", script) < tx);
    profile.tiers[0].above = true;
    process.SetSettings(profile, process.Width());
    REQUIRE(process.Save(indices.pindRecordOwner(), nullptr, CDocxExport::Scope::Database,
        path.c_str(), bilingual.c_str()));
    document = ReadDocxXml(bilingual);
    auto table = document.find("<w:tbl>");
    REQUIRE(table != std::string::npos);
    CHECK(document.find(u8">\u05e9\u05de\u05e9 \u05d9\u05e8\u05d7 \u05db\u05d5\u05db\u05d1\u05d9\u05dd<") < table);
    CHECK(document.find("<w:bidi/>") < table);
    CHECK(document.find("<w:bidiVisual/>") == std::string::npos);
    CHECK(document.find("<w:jc w:val=\"left\"/>", table) < document.find("</w:tblPr>", table));
    profile.tiers[0].included = false;
    process.SetSettings(profile, process.Width());
    REQUIRE(process.Save(indices.pindRecordOwner(), nullptr, CDocxExport::Scope::Database,
        path.c_str(), bilingual.c_str()));
    document = ReadDocxXml(bilingual);
    CHECK(document.find(u8"\u05e9\u05de\u05e9") == std::string::npos);
    CHECK(document.find(">shemesh<") != std::string::npos);
    CHECK(document.find("<w:bidiVisual/>") == std::string::npos);

    // Keep RTL word groups but use the LTR parse source for the columns within
    // each word, even when that source is hidden and the breakdown is moved.
    profile.tiers = {{"script"}, {"mb"}, {"tx", false}};
    profile.alignMorphemes = true;
    process.SetSettings(profile, process.Width());
    REQUIRE(process.Save(indices.pindRecordOwner(), nullptr, CDocxExport::Scope::Database,
        path.c_str(), bilingual.c_str()));
    document = ReadDocxXml(bilingual);
    CHECK(document.find("<w:bidiVisual/>") == std::string::npos);
    const auto tablePropertiesStart = document.find("<w:tblPr>");
    const auto tablePropertiesEnd = document.find("</w:tblPr>", tablePropertiesStart);
    REQUIRE(tablePropertiesEnd != std::string::npos);
    CHECK(document.find("<w:jc w:val=\"left\"/>", tablePropertiesStart) < tablePropertiesEnd);
    REQUIRE(document.find(">kokhav<") != std::string::npos);
    REQUIRE(document.find(">-im<") != std::string::npos);
    CHECK(document.find(">kokhav<") < document.find(">-im<"));
    CHECK(document.find(">-im<") < document.find(">yareach<"));
    CHECK(document.find(">kokhavim<") == std::string::npos);

    auto clipboard = FormatClipboard(CRecordFormatter(processes, nullptr, profile).Format(*entry), profile, process.Width());
    REQUIRE(clipboard.html.find("<table dir=\"ltr\"") != std::string::npos);
    const auto stars = clipboard.html.find(u8">\u05db\u05d5\u05db\u05d1\u05d9\u05dd<");
    const auto sunCell = clipboard.html.find(u8">\u05e9\u05de\u05e9<");
    REQUIRE(stars != std::string::npos);
    REQUIRE(sunCell != std::string::npos);
    CHECK(stars < sunCell);
    CHECK(clipboard.html.find("colspan=\"2\"") != std::string::npos);
    CHECK(clipboard.html.find("padding-left:0.75pt;padding-right:0.75pt;") != std::string::npos);
    CHECK(clipboard.html.find("text-align:start;") != std::string::npos);
    CHECK(clipboard.html.find("align=\"right\"") != std::string::npos);
    REQUIRE(clipboard.html.find(">kokhav<") != std::string::npos);
    REQUIRE(clipboard.html.find(">-im<") != std::string::npos);
    CHECK(clipboard.html.find(">kokhav<") < clipboard.html.find(">-im<"));
    CHECK(clipboard.html.find(">-im<") < clipboard.html.find(">yareach<"));
    CHECK(clipboard.html.find(">kokhavim<") == std::string::npos);
    CHECK(clipboard.rtf.find("\\ltrrow") != std::string::npos);
    CHECK(clipboard.rtf.find("\\rtlrow") == std::string::npos);
    CHECK(clipboard.rtf.find("\\taprtl") == std::string::npos);
    const auto rtfKokhav = clipboard.rtf.find("kokhav}");
    const auto rtfSuffix = clipboard.rtf.find("-im}");
    const auto rtfYareach = clipboard.rtf.find("yareach}");
    REQUIRE(rtfKokhav != std::string::npos);
    REQUIRE(rtfSuffix != std::string::npos);
    REQUIRE(rtfYareach != std::string::npos);
    CHECK(rtfKokhav < rtfSuffix);
    CHECK(rtfSuffix < rtfYareach);
    CHECK(clipboard.rtf.find("\\clmgf") != std::string::npos);
    CHECK(clipboard.rtf.find("\\clmrg") != std::string::npos);
    CHECK(clipboard.rtf.find("\\rtlpar") != std::string::npos);
    CHECK(clipboard.rtf.find("\\ltrpar\\qr") != std::string::npos);
    CHECK(clipboard.rtf.find("Tbx mb;") != std::string::npos);
    CHECK(clipboard.rtf.find("Tbx tx;") == std::string::npos);
    auto count = [&](const std::string& control) {
        size_t total = 0;
        for (auto at = clipboard.rtf.find(control); at != std::string::npos;
             at = clipboard.rtf.find(control, at + control.size()))
            ++total;
        return total;
    };
    CHECK(count("\\cellx") == count("\\cell\n"));
}

namespace {
// Drive only dialogs initialized on the current test thread. Post the
// response so MFC completes initialization before handling OK or Cancel.
LRESULT CALLBACK RespondToExportDialog(int code, WPARAM w, LPARAM l)
{
    if (code == HC_ACTION)
    {
        const auto& message = *reinterpret_cast<CWPRETSTRUCT*>(l);
        if (message.message == WM_INITDIALOG)
        {
            HWND dialog = message.hwnd;
            int response = IDCANCEL;
            if (HWND option = ::GetDlgItem(dialog, IDC_DOCX_FORMAT))
            {
                ::SendMessage(option, BM_CLICK, 0, 0);
                response = IDOK;
            }
            else if (HWND name = ::GetDlgItem(dialog, IDC_Export_edtName))
            {
                wchar_t value[64]{};
                ::GetWindowTextW(name, value, 64);
                const bool editing = std::wstring(value) == L"Garden report";
                ::SetWindowTextW(name, editing ? L"Discard me" : L"Garden report");
                ::SetDlgItemTextW(dialog, IDC_Export_edtCCT, editing ? L"Discard.cct" : L"");
                ::SetDlgItemTextW(dialog, IDC_Export_edtOutputFile, editing ? L"Discard.docx" : L"Garden.docx");
                ::SendDlgItemMessageW(dialog, IDC_Export_chkOverwrite, BM_SETCHECK,
                                     editing ? BST_UNCHECKED : BST_CHECKED, 0);
                ::SendDlgItemMessageW(dialog, IDC_Export_chkAddAlphDiv, BM_SETCHECK,
                                     editing ? BST_UNCHECKED : BST_CHECKED, 0);
                if (!editing) response = IDOK;
            }
            ::PostMessage(dialog, WM_COMMAND, response, 0);
        }
    }
    return ::CallNextHookEx(nullptr, code, w, l);
}
}

TEST_CASE_FIXTURE(DictionaryProject, "DOCX modal Add and Cancel preserve the selected export")
{
    const auto path = folder / "Export.prj";
    std::ofstream(path) << "\\+ShProjectSettings\n\\AutoWrap\n\\-ShProjectSettings\n";
    auto& project = CShwApp_Test::Project(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    auto type = project->ptypset()->ptypNew("Exports", "entry");
    auto owner = type->pexpset();
    CFormattingProfile profile;
    profile.excludedMarkers = "note";
    REQUIRE(InitializeDialogResources());
    struct Hook {
        HHOOK handle = ::SetWindowsHookEx(WH_CALLWNDPROCRET, RespondToExportDialog,
            nullptr, GetCurrentThreadId());
        ~Hook() { if (handle) ::UnhookWindowsHookEx(handle); }
    };
    CSetEl* added = nullptr;
    {
        Hook hook;
        REQUIRE(hook.handle != nullptr);
        REQUIRE(owner->bAdd(&added));
        REQUIRE(added != nullptr);
        CHECK_FALSE(added->bModify());
    }
    auto saved = owner->pexpSearch("Garden report");
    REQUIRE(saved != nullptr);
    REQUIRE(added == saved);
    REQUIRE(std::string(saved->pszType()) == "DOCX");
    CHECK(saved->bCanAutoOpen());
    const auto propertiesFile = folder / "ExportProperties.typ";
    REQUIRE(type->bWriteProperties(propertiesFile.u8string().c_str(), TRUE));
    Str8 propertiesText;
    REQUIRE(propertiesText.bReadFile(propertiesFile.u8string().c_str()));
    CHECK(propertiesText.Find("Garden.docx") >= 0);
    CHECK(propertiesText.Find("Discard") < 0);
    CHECK(propertiesText.Find("\\OverwriteOutputFile") >= 0);
    CHECK(propertiesText.Find("\\AddAlphDiv") >= 0);
    CHECK(owner->pexpSearch("Discard me") == nullptr);
    static_cast<CDocxExport*>(saved)->SetSettings(profile, 9360);

    REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
    CIndexSet indices(type, 80, FALSE);
    auto entry = new CRecord(new CField(type->pmkrRecord(), "daisy"));
    entry->Add(new CField(type->pmkrset()->pmkrSearch_AddIfNew("note"), "draft only"));
    indices.AddRecord(entry);
    auto output = folder / "Report.docx";
    REQUIRE(static_cast<CDocxExport*>(saved)->Save(indices.pindRecordOwner(), nullptr,
        CDocxExport::Scope::Database, path.c_str(), output.c_str()));
    auto xml = ReadDocxXml(output);
    CHECK(xml.find("daisy") != std::string::npos);
    CHECK(xml.find("draft only") == std::string::npos);
}

TEST_CASE("DOCX export resources include the format and properties controls")
{
    const auto instance = GetModuleHandle(nullptr);
    HWND choose = ::CreateDialogW(instance, MAKEINTRESOURCEW(IDD_Export), nullptr, nullptr);
    REQUIRE(choose != nullptr);
    wchar_t caption[128]{};
    ::GetDlgItemTextW(choose, IDC_DOCX_FORMAT, caption, 128);
    CHECK(std::wstring(caption) == L"&Formatted Interlinear / Dictionary (DOCX)");
    // MFC DDX_Radio maps this group to the export type enum in tab order.
    HWND button = ::GetDlgItem(choose, IDC_Export_optSF);
    for (int id : { IDC_Export_optSF, IDC_Export_optRTF, IDC_Export_optXML,
                    IDC_Export_optMDF, IDC_DOCX_FORMAT })
    {
        REQUIRE(button != nullptr);
        CHECK(::GetDlgCtrlID(button) == id);
        button = ::GetWindow(button, GW_HWNDNEXT);
    }
    ::SendDlgItemMessage(choose, IDC_DOCX_FORMAT, BM_CLICK, 0, 0);
    CHECK(::IsDlgButtonChecked(choose, IDC_DOCX_FORMAT) == BST_CHECKED);
    ::SendDlgItemMessage(choose, IDC_Export_optXML, BM_CLICK, 0, 0);
    CHECK(::IsDlgButtonChecked(choose, IDC_DOCX_FORMAT) == BST_UNCHECKED);
    REQUIRE(::DestroyWindow(choose));

    HWND properties = ::CreateDialogW(instance, MAKEINTRESOURCEW(IDD_DOCX_EXPORT), nullptr, nullptr);
    REQUIRE(properties != nullptr);
    ::GetWindowTextW(properties, caption, 128);
    CHECK(std::wstring(caption) == L"DOCX Export Process Properties");
    for (int control : {IDC_DOCX_EDIT, IDC_Export_edtName, IDC_Export_edtCCT,
                        IDC_Export_btnBrowseCCT, IDC_Export_edtOutputFile,
                        IDC_Export_btnBrowseOutputFile, IDC_Export_chkCheckConsistency,
                        IDC_Export_chkOverwrite, IDC_Export_chkAddAlphDiv})
        CHECK(::GetDlgItem(properties, control) != nullptr);
    REQUIRE(::DestroyWindow(properties));
}
