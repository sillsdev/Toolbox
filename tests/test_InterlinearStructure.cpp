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


TEST_CASE_FIXTURE(DictionaryProject, "Formatting profiles survive reopening a database type")
{
    const auto path = folder / "Print.prj";
    std::ofstream(path) << "\\+ShProjectSettings\n\\AutoWrap\n\\-ShProjectSettings\n";
    auto& project = CShwApp_Test::Project(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    auto type = project->ptypset()->ptypNew("Print", "entry");
    auto profile = CFormattingProfile::PaperExample();
    profile.name = "Notes";
    profile.breakdown = "pieces";
    profile.translation = "english";
    profile.wordGapTwips = 90;
    REQUIRE(type->SaveFormattingProfile(profile));
    type->pexpset()->Add(new CDocxExport("Print document", type->pexpset()));
    REQUIRE(type->bWriteProperties((folder / "Print.typ").u8string().c_str(), TRUE));
    CShwApp_Test::ResetProject(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    CNoteList notes;
    auto proxy = project->ptypset()->ptrxSearch("Print");
    REQUIRE(proxy);
    auto restored = proxy->ptyp(notes);
    REQUIRE(restored);
    REQUIRE(restored->FormattingProfiles().Custom().size() == 1);
    auto docx = restored->pexpset()->pexpSearch("Print document");
    REQUIRE(docx);
    CHECK(std::string(docx->pszType()) == "DOCX");
    auto saved = restored->FormattingProfiles().Get("Notes");
    CHECK(saved.breakdown == "pieces");
    CHECK(saved.translation == "english");
    CHECK(saved.wordGapTwips == 90);
    CHECK(saved.numberPlaceholder);
}


TEST_CASE_FIXTURE(DictionaryProject, "Formatting settings dialog saves variations and leaves cancelled edits alone")
{
    const auto path = folder / "Profiles.prj";
    std::ofstream(path) << "\\+ShProjectSettings\n\\AutoWrap\n\\-ShProjectSettings\n";
    auto& project = CShwApp_Test::Project(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    auto type = project->ptypset()->ptypNew("Profiles", "entry");
    // Console tests have no WinMain to set up MFC resource handles.
    REQUIRE(AfxWinInit(GetModuleHandle(nullptr), nullptr, GetCommandLine(), SW_HIDE));
    FormattingDialog settings(*type, &frame, nullptr);
    REQUIRE(settings.Create(IDD_FORMATTED_SETTINGS, &frame));
    CHECK_FALSE(settings.IsWindowVisible());
    auto list = static_cast<CComboBox*>(settings.GetDlgItem(IDC_FMT_PROFILE));
    REQUIRE(list->GetCount() == 2);
    list->SetCurSel(1);
    settings.SendMessage(WM_COMMAND, MAKEWPARAM(IDC_FMT_PROFILE, CBN_SELCHANGE),
                         reinterpret_cast<LPARAM>(list->GetSafeHwnd()));
    CHECK(settings.IsDlgButtonChecked(IDC_FMT_NUMBER) == BST_CHECKED);
    settings.SetDlgItemText(IDC_FMT_NAME, _T("Article"));
    settings.SetDlgItemText(IDC_FMT_WIDTH, _T("5"));
    settings.CheckDlgButton(IDC_FMT_ATTRIB, BST_CHECKED);
    REQUIRE(settings.SaveSettings());
    settings.DestroyWindow();
    CHECK(type->FormattingProfiles().ClipboardWidth() == 7200);
    CHECK(type->FormattingProfiles().ClipboardName() == "Article");
    CHECK(type->FormattingProfiles().Get("Article").trailingAttribution);
    CHECK_FALSE(type->FormattingProfiles().Get("Paper example").trailingAttribution);

    FormattingDialog reopened(*type, &frame, nullptr);
    REQUIRE(reopened.Create(IDD_FORMATTED_SETTINGS, &frame));
    CHECK(reopened.IsDlgButtonChecked(IDC_FMT_ATTRIB) == BST_CHECKED);
    reopened.SetDlgItemText(IDC_FMT_NAME, _T("Discarded"));
    reopened.DestroyWindow();
    CHECK(type->FormattingProfiles().Custom().size() == 1);
    Str8 exportName("Complete text");
    FormattingDialog exportSettings(*type, &frame, &exportName);
    REQUIRE(exportSettings.Create(IDD_FORMATTED_SETTINGS, &frame));
    CHECK_FALSE(exportSettings.GetDlgItem(IDC_FMT_WIDTH)->IsWindowEnabled());
    exportSettings.SetDlgItemText(IDC_FMT_NAME, _T("Book"));
    REQUIRE(exportSettings.SaveSettings());
    exportSettings.DestroyWindow();
    CHECK(exportName == "Book");
    CHECK(type->FormattingProfiles().ClipboardName() == "Article");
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
    REQUIRE(window->lNumRecEls() == 3);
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
    p.name = "Aligned";
    p.text = "line";
    p.breakdown = "parts";
    p.gloss = "sense";
    p.translation = "meaning";
    p.hideText = false;
    p.hidePartOfSpeech = false;
    p.alignMorphemes = true;
    REQUIRE(type->SaveFormattingProfile(p));
    std::istringstream options("\\+expDocx Examples\n\\profile Aligned\n\\widthTwips 8640\n\\-expDocx\n");
    CNoteList notes;
    Object_istream input(options, notes);
    CExportProcess* process = nullptr;
    REQUIRE(CDocxExport::Read(input, type->pexpset(), &process));
    type->pexpset()->Add(process);
    CIndexSet indices(type, 80, FALSE);
    auto entry = new CRecord(new CField(type->pmkrRecord(), "bloom"));
    entry->Add(new CField(marker("definition", "Definition"), "To open into flower."));
    entry->Add(new CField(text,  "Buds    open."));
    entry->Add(new CField(parts, "bud -s  open"));
    entry->Add(new CField(gloss, "BUD PL  OPEN"));
    entry->Add(new CField(pos,   "N   PL  VERB"));
    entry->Add(new CField(translation, "The buds open."));
    entry->Add(new CField(translation, "Blossoms appear."));
    entry->Add(new CField(marker("note", "Note"), u8"Compare caf\u00e9 & garden <spring>."));
    indices.AddRecord(entry);
    auto output = folder / "Garden.docx";
    REQUIRE(static_cast<CDocxExport*>(process)->Save(indices.pindRecordOwner(), nullptr,
        CDocxExport::Scope::Database, path.c_str(), output.c_str()));
    auto xml = ReadDocxXml(output);
    CHECK(xml.find("<w:tblLayout w:type=\"fixed\"") != std::string::npos);
    CHECK(xml.find("ExamplePs") != std::string::npos);
    CHECK(xml.find("VERB") != std::string::npos);
    CHECK(xml.find("<w:gridSpan w:val=\"2\"") != std::string::npos);
    CHECK(xml.find("ExampleTx") != std::string::npos);
    CHECK(xml.find("ExampleParend") != std::string::npos);
    CHECK(xml.find("The buds open.") < xml.find("Blossoms appear."));
    CHECK(xml.find("Blossoms appear.") != std::string::npos);
    CHECK(xml.find(u8"caf\u00e9 &amp; garden &lt;spring&gt;") != std::string::npos);
    auto styles = ReadDocxXml(output, L"/word/styles.xml");
    CHECK(styles.find("ExampleMb") != std::string::npos);
    CHECK(styles.find("ExampleGe") != std::string::npos);
    CHECK(styles.find("ExampleFt") != std::string::npos);
    CHECK(styles.find("Definition") != std::string::npos);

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
    REQUIRE(static_cast<CDocxExport*>(process)->Save(indices.pindRecordOwner(), nullptr,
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
    auto& project = CShwApp_Test::Project(app);
    REQUIRE(CProject::s_bConstruct(path.u8string().c_str(), TRUE, "1.2.3", &project));
    auto type = project->ptypset()->ptypNew("Scripts", "entry");
    auto marker = [&](const char* name) {
        return type->pmkrset()->pmkrSearch_AddIfNew(name, type->pmkrRecord(), name);
    };
    CNoteList notes;
    auto rtl = project->plngset()->plngSearch_AddIfNew("RTL", notes);
    rtl->SetRightToLeft(TRUE);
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
    CHECK(xml.find("<w:bidiVisual/>") > xml.find(">Arabic<"));
    auto hebrew = xml.find(">Hebrew<");
    REQUIRE(hebrew != std::string::npos);
    CHECK(xml.find("<w:bidiVisual/>", hebrew) < xml.find(">sun<", hebrew));
    CHECK(xml.find("<w:bidiVisual/>") < xml.find(">the-sun<"));
    CHECK(xml.find("<w:bidi/>") != std::string::npos);
    const auto sun = xml.find(">sun<", hebrew);
    REQUIRE(sun != std::string::npos);
    const auto cell = xml.rfind("<w:tc>", sun);
    REQUIRE(cell != std::string::npos);
    CHECK(xml.find("<w:jc w:val=\"right\"/>", cell) < sun);
    CHECK(xml.find("<w:bidi w:val=\"0\"/>", cell) < sun);
}

TEST_CASE("DOCX export resources include the format and properties controls")
{
    const auto instance = GetModuleHandle(nullptr);
    HWND choose = ::CreateDialogW(instance, MAKEINTRESOURCEW(IDD_Export), nullptr, nullptr);
    REQUIRE(choose != nullptr);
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
    CHECK(::GetDlgItem(properties, IDC_DOCX_PROFILE) != nullptr);
    CHECK(::GetDlgItem(properties, IDC_DOCX_EDIT) != nullptr);
    CHECK(::GetDlgItem(properties, IDC_DOCX_WIDTH) != nullptr);
    REQUIRE(::DestroyWindow(properties));
}
