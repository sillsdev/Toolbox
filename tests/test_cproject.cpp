#include "test_common.h"
#include "mainfrm.h"
#include "not.h"
#include "obstream.h"
#include <memory>
#include <sstream>

#include "tools.h"
#include "lng.h"
#include "typ.h"
#include "corpus.h"
#include "ProjectIni.h"
#include "FileSafety.h"

TEST_CASE("File Open is available before a project is loaded")
{
    struct OpenCommand : CCmdUI
    {
        BOOL enabled = FALSE;
        void Enable(BOOL value) override { enabled = value; }
    } command;
    auto app = Shw_papp();
    REQUIRE_FALSE(app->bProjectOpen());
    app->OnUpdateFileOpen(&command);
    CHECK(command.enabled);
}

TEST_CASE("Startup remembers Unicode project paths in a plain Windows INI")
{
    const auto ini = fs::temp_directory_path() /
        (L"ToolboxStartup-" + std::to_wstring(GetCurrentProcessId()) + L".ini");
    REQUIRE_FALSE(fs::exists(ini));
    const auto file = fs::path(L"C:\\Projects") / std::wstring(100, L'\u0924') /
        L"Espa\u00F1ol \u4E2D\u6587" / L"Settings" / L"Toolbox Project.prj";
    const auto path = file.u8string();
    CHECK(WritePrivateProfileStringW(L"Test", L"Last", swUTF16(ProjectIni::EncodePath(path.c_str())), ini.c_str()));
    wchar_t saved[4096] = {};
    CHECK(GetPrivateProfileStringW(L"Test", L"Last", L"", saved, _countof(saved), ini.c_str()) > 0);
    CHECK(ProjectIni::DecodePath(sUTF8(saved)) == path.c_str());
    fs::remove(ini);

    CHECK(ProjectIni::EncodePath("C:\\Old.prj") == "C:\\Old.prj");
    CHECK(ProjectIni::DecodePath("C:\\Old.prj") == "C:\\Old.prj");
    CHECK(ProjectIni::DecodePath("").IsEmpty());
    CHECK(ProjectIni::DecodePath("utf8:ABC").IsEmpty());
    CHECK(ProjectIni::DecodePath("utf8:GG").IsEmpty());
}

TEST_CASE("Export checks the selected file, not only its basename")
{
    const auto folder = fs::temp_directory_path() / (L"ExportGuard-" + std::to_wstring(GetCurrentProcessId()));
    REQUIRE(fs::create_directory(folder));
    const auto source = folder / L"\u0924-\u00F1.txt";
    const auto alias = folder / L"alias.txt";
    const auto other = folder / L"other";
    std::ofstream(source) << "original";
    fs::create_directory(other);
    fs::create_hard_link(source, alias);

    CHECK_FALSE(CanExportTo(source.c_str(), source.c_str()));
    CHECK_FALSE(CanExportTo(source.c_str(), (folder / L"\u0924-\u00D1.TXT").c_str()));
    CHECK_FALSE(CanExportTo(source.c_str(), (other / L".." / source.filename()).c_str()));
    CHECK_FALSE(CanExportTo(source.c_str(), alias.c_str()));
    CHECK(CanExportTo(source.c_str(), (other / source.filename()).c_str()));
    CHECK_FALSE(CanExportTo(source.c_str(), L""));
    fs::remove(alias);
    fs::remove(source);
    fs::remove(other);
    fs::remove(folder);
}

TEST_CASE("A delayed write failure is reported when closing the output")
{
    const auto path = fs::temp_directory_path() / (L"WriteCheck-" + std::to_wstring(GetCurrentProcessId()));
    HANDLE lock = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(lock != INVALID_HANDLE_VALUE);
    REQUIRE(LockFile(lock, 0, 0, 4096, 0));
    FILE* output = _wfsopen(path.c_str(), L"ab", _SH_DENYNO);
    REQUIRE(output != nullptr);
    char buffer[1024];
    REQUIRE(setvbuf(output, buffer, _IOFBF, sizeof(buffer)) == 0);
    CHECK(fputs("pending", output) != EOF);
    CHECK_FALSE(CloseOutput(output));
    CloseHandle(lock);
    CHECK(fs::file_size(path) == 0);
    fs::remove(path);
}

TEST_CASE("Long Unicode paths retain their directory and filename")
{
    std::string folder;
    for (int i = 0; i < 90; ++i)
        folder += u8"\u0924"; // Devanagari, three UTF-8 bytes per character

    const std::string directory = "C:\\" + folder + "\\" + std::string(65, 'a') + "\\";
    const std::string database = directory + "db.txt";
    REQUIRE(fs::u8path(database).native().size() == 166);
    CHECK(sGetDirPath(database.c_str()) == directory.c_str());
    CHECK(sChangeFileExt(database.c_str(), ".bak") == (directory + "db.bak").c_str());

    const std::string stem = folder + u8".\u6F22\u00F1";
    const std::string filename = stem + ".typ";
    const std::string relative = "..\\Data\\" + filename;
    CHECK(sGetFileName(relative.c_str()) == filename.c_str());
    CHECK(sGetFileName(relative.c_str(), FALSE) == stem.c_str());
    CHECK(sGetFileExt(relative.c_str()) == "typ");

    std::unique_ptr<CProject> project(CProject_Test::Create((directory + "Sample.prj").c_str()));
    CHECK(project->sStoredPath(database.c_str()) == ".\\db.txt");
    CHECK(project->sResolvedPath(".\\db.txt", TRUE) == database.c_str());
}

TEST_CASE("SF export applies a change table using long Unicode paths")
{
    extern BOOL bApplyCCT(Str8 table, Str8 output);
    const auto folder = fs::temp_directory_path() /
        (L"Export-" + std::to_wstring(GetCurrentProcessId()) + std::wstring(120, L'\u0924'));
    REQUIRE(fs::create_directory(folder));
    const auto table = folder / L"\u092A\u0930\u0940\u0915\u094D\u0937\u0923.cct";
    const auto output = folder / L"\u092A\u0930\u093F\u0923\u093E\u092E.txt";
    std::ofstream(table) << "begin >\n'frog' > 'FROG-CC-SUCCESS'\n"
                            "'amphibian' > 'AMPHIBIAN-CC-SUCCESS'\n";
    std::ofstream(output) << "\\lx frog\n\\ge amphibian PATH TEST 123\n";

    CHECK(bApplyCCT(table.u8string().c_str(), output.u8string().c_str()));
    Str8 result;
    CHECK(result.bReadFile(output.u8string().c_str()));
    CHECK(result == "\\lx FROG-CC-SUCCESS\n\\ge AMPHIBIAN-CC-SUCCESS PATH TEST 123\n");

    fs::remove(output);
    fs::remove(table);
    fs::remove(folder);
}

TEST_CASE("Path splitting preserves Windows prefixes and separators")
{
    CHECK(sGetDirPath("db.txt") == "");
    CHECK(sGetDirPath("C:db.txt") == "C:");
    CHECK(sGetDrive("C:db.txt") == "C:");
    CHECK(sGetFileName("C:db.txt") == "db.txt");
    CHECK(sGetDirPath("\\\\server\\share\\db.txt") == "\\\\server\\share\\");
    CHECK(sGetDirPath("../Data.v1/db") == "../Data.v1/");
    CHECK(sGetFileExt("../Data.v1/db") == "");
}

static const char* psz_ShProjectSettings = "ShProjectSettings";
static const char* psz_AutoWrap = "AutoWrap";
static const char* psz_NoAutoWrap = "NoAutoWrap";

TEST_CASE("Project paths use the open databases to infer the root")
{
    std::unique_ptr<CProject> project(CProject_Test::Create("C:\\Old\\Moved\\Settings\\Sample.prj"));
    std::string dataFile = "C:\\Old\\Settings\\Local.txt";
    bool parentRoot = false;
    SUBCASE("A sibling data file widens the root")
    {
        dataFile = "C:\\OLD\\Data\\Dictionary.txt";
        parentRoot = true;
    }
    SUBCASE("A settings-local file keeps the root at Settings") {}

    // Put the legacy location after the open-file list to exercise the layout pass.
    std::istringstream settings("\\+ShProjectSettings\n"
        "\\+dblst\n\\+db " + dataFile + "\n\\-db\n\\-dblst\n"
        "\\ProjectPath C:\\Old\\Settings\\Sample.prj\n\\-ShProjectSettings\n");
    CNoteList notes;
    Object_istream stream(settings, notes);
    CProject_Test::ReadLayout(*project, stream);

    CHECK(project->sResolvedPath("C:\\Old\\Settings\\Local.txt", TRUE) ==
        "C:\\Old\\Moved\\Settings\\Local.txt");
    CHECK(project->sResolvedPath("..\\Data\\Dictionary.txt", TRUE) ==
        "C:\\Old\\Moved\\Data\\Dictionary.txt");
    CHECK(project->sResolvedPath("C:\\Older\\Shared.txt", TRUE) == "C:\\Older\\Shared.txt");
    CHECK(project->sResolvedPath("D:\\Shared\\External.txt", TRUE) == "D:\\Shared\\External.txt");
    CHECK(project->sResolvedPath("C:\\Old\\Settings\\External.txt", FALSE) ==
        "C:\\Old\\Settings\\External.txt");
    CHECK(project->sStoredPath("C:\\Old\\Moved\\Settings\\Local.txt") == ".\\Local.txt");
    CHECK(project->sStoredPath("D:\\Shared\\External.txt") == "D:\\Shared\\External.txt");

    if (parentRoot)
        {
        CHECK(project->sResolvedPath(dataFile.c_str(), TRUE) == "C:\\Old\\Moved\\Data\\Dictionary.txt");
        CHECK(project->sStoredPath("C:\\Old\\Moved\\Data\\Dictionary.txt") == "..\\Data\\Dictionary.txt");
        CProject_Test::SetSavingRoot(*project, "C:\\Old\\Moved\\Settings");
        CHECK(project->sStoredPath("C:\\Old\\Moved\\Data\\Dictionary.txt") ==
            "C:\\Old\\Moved\\Data\\Dictionary.txt");
        CProject_Test::SetSavingRoot(*project, "");
        CHECK(project->sStoredPath("C:\\Old\\Moved\\Data\\Dictionary.txt") == "..\\Data\\Dictionary.txt");
        }
    else
        {
        CHECK(project->sResolvedPath("C:\\Old\\Data\\Dictionary.txt", TRUE) ==
            "C:\\Old\\Data\\Dictionary.txt");
        CHECK(project->sStoredPath("C:\\Old\\Moved\\Data\\Dictionary.txt") ==
            "C:\\Old\\Moved\\Data\\Dictionary.txt");
        }
}

TEST_CASE("Create CProject")
{
    CShwApp* pApp = (CShwApp*)Shw_papp();
    CMainFrame dummyMainFrame;
    CWnd* pOldWnd = pApp->m_pMainWnd;
    pApp->m_pMainWnd = &dummyMainFrame;

    SUBCASE("Recognize and read a project in a long Unicode directory")
    {
        const auto folder = fs::temp_directory_path() /
            (L"Toolbox-" + std::to_wstring(GetCurrentProcessId()) + std::wstring(90, L'\u0924'));
        const auto file = folder / L"Toolbox Project \u6F22\u00F1.prj";
        const std::string path = file.u8string();
        if (fs::create_directory(folder))
        {
            const auto language = folder / L"English.lng";
            const auto type = folder / L"Dictionary.typ";
            std::ofstream(language) << "\\+LanguageEncoding English\n\\ver 5.0\n\\-LanguageEncoding\n";
            std::ofstream(type) << "\\+DatabaseType Dictionary\n\\ver 5.0\n\\-DatabaseType\n";
            const auto corpusFile = folder / L"Texto \u00F1.txt";
            std::ofstream(corpusFile) << "\\tx sample\n";
            std::ofstream(file) << "\\+ShProjectSettings\n\\NoAutoWrap\n"
                "\\+CorpusSet\n\\WordLstCorpus Text\n\\+Corpus Text\n"
                "\\FilesList .\\" << corpusFile.filename().u8string() <<
                "\n\\lng English\n\\WordMarkers \\tx\n\\-Corpus\n\\-CorpusSet\n\\-ShProjectSettings\n";
            CHECK(CProject::s_bIsProjectFile(path.c_str()));
            CShwApp_Test::ResetProject(pApp);
            CHECK(CProject::s_bConstruct(path.c_str(), TRUE, "1.2.3", &CShwApp_Test::Project(pApp)));
            if (auto project = CShwApp_Test::Project(pApp))
            {
                CHECK(project->plngset()->plngSearch("English") != nullptr);
                CHECK(project->ptypset()->ptrxSearch("Dictionary") != nullptr);
                Str8 text;
                CHECK(text.bReadFile(language.u8string().c_str()));
                CHECK(text.Find("LanguageEncoding English") >= 0);
                auto corpus = project->pcorset()->pcorWordLstCorpus();
                CHECK(corpus != nullptr);
                if (corpus)
                {
                    CHECK(corpus->bInitCorpusRead());
                    Str8 line;
                    CHECK(corpus->bGetNextLineOfCorpus(line));
                    CHECK(line.Find("sample") >= 0);
                    CHECK_FALSE(corpus->bGetNextLineOfCorpus(line));
                }
                CHECK_FALSE(CProject_Test::AutoWrap(project));
                CHECK(std::string(CProject_Test::ProjectPath(project)) == path);
                CShwApp_Test::ResetProject(pApp);
            }
            fs::remove(corpusFile);
            fs::remove(language);
            fs::remove(type);
            fs::remove(file);
            fs::remove(folder / L"Default.lng"); // Created during project initialization
            fs::remove(folder);
        }
        else
            FAIL_CHECK("Could not create a fresh project directory");
    }

    SUBCASE("Construction and AutoWrap")
    {
        struct {
            std::string label;
            std::string lineToInclude;
            BOOL expected;
        } testCases[] = {
            {"Missing (Default)", "", TRUE},
            {"Explicitly Disabled", "\\" + std::string(psz_NoAutoWrap), FALSE},
            {"Explicitly Enabled", "\\" + std::string(psz_AutoWrap), TRUE}
        };
        for (auto& tc : testCases) {
            INFO("Testing Case: " << tc.label);
            std::string filename = "adir/test.prj";
            std::string fileContent = std::string("\\+") + psz_ShProjectSettings + "\n"
                + tc.lineToInclude;
            TestFile mockFile(filename, fileContent);
            // When s_bConstruct reaches the line:
            // *ppprj = pprj;
            // It writes the new project's address into the global m_pProject variable.
            CShwApp_Test::ResetProject(pApp);
            bool ok = CProject::s_bConstruct(
                mockFile.c_str(),
                TRUE,
                "1.2.3",
                &CShwApp_Test::Project(pApp));
            CHECK_MESSAGE(ok, "Project construction returned FALSE");
            CProject* pprj = CShwApp_Test::Project(pApp);
            if (pprj != nullptr) {
                CHECK(CProject_Test::AutoWrap(pprj) == tc.expected);
                CHECK(std::string(CProject_Test::ProjectPath(pprj)) == mockFile.c_str());
                CHECK(TestFile::normalize_path((const char*)CProject_Test::SettingsDirPath(pprj))
                    == TestFile::normalize_path(mockFile.dir_str()));
                CHECK(std::string(CProject_Test::ProjectName(pprj)) == mockFile.filename_str());
                CShwApp_Test::ResetProject(pApp);
            }
            else {
                CHECK_MESSAGE(false, "pProject is NULL");
            }
        }
    }
    pApp->m_pMainWnd = pOldWnd;
}
