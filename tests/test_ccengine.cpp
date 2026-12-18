#include "doctest.h"
#include <windows.h>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>

// ccdll.h defines the C API exposed by ccengine
#include "ccdll.h"

// Static or lambda-compatible callback for compile errors
static int WINAPI SilentCompileErrorCallback(char* lpszMessage, unsigned iLine, unsigned iCharacter) {
    return 0;
}

static int WINAPI SilentCCErrorCallback(short nMsgIndex, unsigned short wParam, unsigned long lParam, long* lpUserData) {
    return 0;
}

TEST_SUITE("CCEngine") {
    TEST_CASE("Load a table and process files in a long Unicode directory") {
        namespace fs = std::filesystem;
        const auto folder = fs::temp_directory_path() /
            (L"CC-" + std::to_wstring(GetCurrentProcessId()) + std::wstring(90, L'\u0924'));
        REQUIRE(fs::create_directory(folder));
        const auto table = folder / L"\u6F22.cct";
        const auto input = folder / L"espa\u00F1ol.txt";
        const auto output = folder / L"output.txt";
        std::ofstream(table) << "begin >\n'a' > 'b'\n";
        std::ofstream(input) << std::string(4097, 'a') << '\n';

        HANDLE handle = nullptr;
        CHECK(CCLoadTable2(table.u8string().data(), &handle) == CC_SUCCESS);
        if (handle) {
            CHECK(CCProcessFile(handle, input.u8string().data(), output.u8string().data(), FALSE) == CC_SUCCESS);
            CCUnloadTable(handle);
            std::ifstream result(output, std::ios::binary);
            std::string bytes(std::istreambuf_iterator<char>(result), {});
            CHECK(bytes == std::string(4097, 'b') + "\r\n");
        }
        fs::remove(output);
        fs::remove(input);
        fs::remove(table);
        fs::remove(folder);
    }

    TEST_CASE("CCProcessFile reports locked input and failed output flushes") {
        namespace fs = std::filesystem;
        const auto folder = fs::temp_directory_path() / (L"CCFailure-" + std::to_wstring(GetCurrentProcessId()));
        REQUIRE(fs::create_directory(folder));
        const auto input = folder / L"input.txt";
        const auto output = folder / L"output.txt";
        std::ofstream(input) << "a\n";
        std::ofstream(output) << "";
        fs::path locked;
        SUBCASE("read") { locked = input; }
        SUBCASE("write") { locked = output; }
        HANDLE file = CreateFileW(locked.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        REQUIRE(file != INVALID_HANDLE_VALUE);
        REQUIRE(LockFile(file, 0, 0, 4096, 0));
        HANDLE table = nullptr;
        char rules[] = "begin >\n'a' > 'b'\n";
        REQUIRE(CCLoadTableFromBuffer(rules, &table) == CC_SUCCESS);
        CCSetErrorCallBack(table, SilentCCErrorCallback);
        CHECK(CCProcessFile(table, input.u8string().data(), output.u8string().data(), TRUE) != CC_SUCCESS);
        CCUnloadTable(table);
        CloseHandle(file);
        fs::remove(input);
        fs::remove(output);
        fs::remove(folder);
    }

    TEST_CASE("Syntax error reporting in table") {
        const char* badScript = "begin > 'unclosed\n";
        HANDLE hTable = NULL;

        // Use the error-callback version to prevent the Windows MessageBox dialog
        int rc = CCLoadTableFromBufferWithErrorCallback(
            badScript,
            &hTable,
            SilentCompileErrorCallback
        );

        CHECK(rc == CC_SYNTAX_ERROR);
        if (hTable != NULL) {
            CCUnloadTable(hTable);
        }
    }

    TEST_CASE("Basic character substitution change table") {
        // Simple CCT table: replace 'a' with 'b', and "foo" with "bar"
        // In CC syntax, 'c' > 'd' or "foo" > "bar"
        const char* cctScript =
            "begin >\n"
            "'a' > 'b'\n"
            "\"foo\" > \"bar\"\n";

        HANDLE hTable = NULL;
        int rc = CCLoadTableFromBuffer(const_cast<char*>(cctScript), &hTable);
        REQUIRE(rc == CC_SUCCESS);
        REQUIRE(hTable != NULL);

        SUBCASE("Process buffer with single and multi-character replacements") {
            char input[] = "cat foo baz";
            int inputLen = static_cast<int>(strlen(input));

            char output[128] = { 0 };
            int outBufLen = sizeof(output) - 1;

            rc = CCProcessBuffer(hTable, input, inputLen, output, &outBufLen);
            CHECK(rc == CC_SUCCESS);
            output[outBufLen] = '\0';

            // 'c' -> 'c', 'a' -> 'b', 't' -> 't', "foo" -> "bar", "baz" -> "bbz"
            CHECK_EQ(std::string(output), "cbt bar bbz");
        }

        SUBCASE("Process buffer requiring table reset/reinitialization") {
            char input[] = "aaaa";
            int inputLen = 4;
            char output[16] = { 0 };
            int outLen = sizeof(output) - 1;

            rc = CCProcessBuffer(hTable, input, inputLen, output, &outLen);
            CHECK(rc == CC_SUCCESS);
            output[outLen] = '\0';
            CHECK_EQ(std::string(output), "bbbb");

            // Verify reinitialize works cleanly
            rc = CCReinitializeTable(hTable);
            CHECK(rc == CC_SUCCESS);
        }

        CHECK(CCUnloadTable(hTable) == CC_SUCCESS);
    }

    TEST_CASE("CCT with Store and QueryStore") {
        // When 'X' is encountered, put "InitialValue" into store(myStore)
        // and replace 'X' with that store's content.
        const char* cctScript =
            "begin >\n"
            "'X' > store(myStore) 'InitialValue' endstore out(myStore)\n";

        HANDLE hTable = NULL;
        int rc = CCLoadTableFromBuffer(const_cast<char*>(cctScript), &hTable);
        REQUIRE(rc == CC_SUCCESS);
        REQUIRE(hTable != NULL);

        // After CCLoadTable...
        CCSetErrorCallBack(hTable, SilentCCErrorCallback);

        // Execute transformation
        char input[] = "X";
        char output[64] = { 0 };
        int outLen = sizeof(output) - 1;

        rc = CCProcessBuffer(hTable, input, 1, output, &outLen);
        CHECK(rc == CC_SUCCESS);
        output[outLen] = '\0';
        CHECK_EQ(std::string(output), "InitialValue");

        // Now query the store that was populated during execution
        char storeVal[64] = { 0 };
        BOOL queried = CCQueryStore(hTable, const_cast<char*>("myStore"), storeVal, sizeof(storeVal));
        CHECK(queried == std::string_view("initialValue").size());
        CHECK_EQ(std::string(storeVal), "InitialValue");

        CCUnloadTable(hTable);
    }
}
