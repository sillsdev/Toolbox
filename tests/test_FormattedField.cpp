#include "test_common.h"
#include "FormattedField.h"
#include "crecpos.h"
#include "RecordFormatter.h"

namespace {
struct StyleFixture
{
    CLangEncSet languages{"1.0", ""};
    CMarkerSet markers{&languages};
    CMarker* paragraph = markers.pmkrAdd_MarkAsNew("body");
    CMarker* emphasis = markers.pmkrSearch_AddIfNew("em", paragraph, "Emphasis");
    CMarker* name = markers.pmkrSearch_AddIfNew("nm", paragraph, "Name");

    StyleFixture()
    {
        CMarker_Test::SetCharacterStyle(emphasis);
        CMarker_Test::SetCharacterStyle(name);
    }
};

std::string VisibleText(const CFormattedField& field)
{
    std::string result;
    for (const auto& run : field.runs)
    {
        auto span = run.source;
        const char* text = span.field->sContents();
        result.append(text + span.begin, span.end - span.begin);
    }
    return result;
}
}

TEST_CASE_FIXTURE(StyleFixture, "Styled fields restore nested and adjacent character styles")
{
    CField field(paragraph, "See |em{a |nm{red} kite}|nm{.} end");
    auto formatted = FormatField({&field, 0, (int)field.GetLength()});
    CHECK(formatted.IsComplete());
    CHECK(formatted.StartsParagraph());
    CHECK(std::string(ExportStyleName(*paragraph)) == "body");
    CHECK(std::string(ExportStyleName(*emphasis)) == "Emphasis");
    CHECK(VisibleText(formatted) == "See a red kite. end");
    REQUIRE(formatted.runs.size() == 6);
    CHECK(formatted.runs[0].style == paragraph);
    CHECK(formatted.runs[1].style == emphasis);
    CHECK(formatted.runs[2].style == name);
    CHECK(formatted.runs[3].style == emphasis);
    CHECK(formatted.runs[4].style == name);
    CHECK(formatted.runs[5].style == paragraph);
}

TEST_CASE_FIXTURE(StyleFixture, "Styled selections use context without including adjacent text")
{
    CField field(name, "a |em{blue sky} b");
    auto formatted = FormatField({&field, 7, 13});
    CHECK_FALSE(formatted.IsComplete());
    CHECK_FALSE(formatted.StartsParagraph());
    CHECK(VisibleText(formatted) == "lue sk");
    REQUIRE(formatted.runs.size() == 1);
    CHECK(formatted.runs.front().style == emphasis);
    CHECK(FormatField({&field, 4, 6}).runs.empty());
    CHECK(field.sContents() == "a |em{blue sky} b");
}

TEST_CASE_FIXTURE(StyleFixture, "Formatted field trims trailing whitespace across styled runs")
{
    CField field(paragraph, "First\n|em{second \t}|nm{\n }\n");
    auto formatted = FormatField({&field, 0, (int)field.GetLength()});
    auto runs = formatted.DisplayRuns();
    REQUIRE(runs.size() == 2);
    CHECK(runs[0].text == "First\n");
    CHECK(runs[1].text == "second");
    CHECK(runs[1].style == emphasis);
    CHECK(formatted.IsComplete());
    CHECK(field.sContents() == "First\n|em{second \t}|nm{\n }\n");
    auto selected = FormatField({&field, 0, 6}).DisplayRuns();
    REQUIRE(selected.size() == 1);
    CHECK(selected[0].text == "First\n");
}

TEST_CASE_FIXTURE(StyleFixture, "Styled fields preserve unrecognized and incomplete markup")
{
    for (const char* literal : {"|unknown{|em{here}}", "|body{literal}", "|em{unclosed", "a |{} b"})
    {
        CField field(paragraph, literal);
        auto result = FormatField({&field, 0, (int)field.GetLength()});
        CHECK(VisibleText(result) == literal);
        REQUIRE(result.runs.size() == 1);
        CHECK(result.runs.front().style == paragraph);
    }
}

TEST_CASE_FIXTURE(StyleFixture, "Record formatting carries a character style across aligned words")
{
    auto gloss = markers.pmkrAdd_MarkAsNew("meaning");
    CMarker_Test::SetInterlinear(paragraph, TRUE);
    CMarker_Test::SetInterlinear(gloss);
    CRecord record(new CField(paragraph, "|em{red kite}"));
    record.Add(new CField(gloss,          "RED     KITE"));
    CRecordFormatter formatter(nullptr);
    auto blocks = formatter.Format(record);
    REQUIRE(blocks.size() == 1);
    const auto& words = std::get<CFormattedBundle>(blocks.front());
    REQUIRE(words.size() == 2);
    REQUIRE(words[0].tiers.size() == 2);
    REQUIRE(words[1].tiers.size() == 2);
    CHECK(VisibleText(words[0].tiers[0]) == "red ");
    CHECK(VisibleText(words[1].tiers[0]) == "kite");
    REQUIRE(words[1].tiers[0].runs.size() == 1);
    CHECK(words[1].tiers[0].runs[0].style == emphasis);
    CHECK(VisibleText(words[1].tiers[1]) == "KITE");

    CRecPos begin(5, record.pfldFirst(), &record);
    CRecPos end(2, record.pfldLast(), &record);
    auto partial = formatter.FormatSelection(begin, end);
    REQUIRE(partial.size() == 2);
    CHECK(VisibleText(std::get<CFormattedField>(partial[0])) == "ed kite");
    CHECK(VisibleText(std::get<CFormattedField>(partial[1])) == "RE");
    CHECK(formatter.FormatSelection(begin, begin).empty());
    CHECK(formatter.FormatSelection(end, begin).empty());
}

TEST_CASE_FIXTURE(StyleFixture, "Record formatting preserves a lower tier when the top is empty")
{
    auto gloss = markers.pmkrAdd_MarkAsNew("meaning");
    CMarker_Test::SetInterlinear(paragraph, TRUE);
    CMarker_Test::SetInterlinear(gloss);
    CRecord record(new CField(paragraph, ""));
    record.Add(new CField(gloss, "unpaired |em{text}"));
    record.Add(new CField(name, "after"));
    auto result = CRecordFormatter(nullptr).Format(record);
    REQUIRE(result.size() == 3);
    CHECK(VisibleText(std::get<CFormattedField>(result[1])) == "unpaired text");
    CHECK(VisibleText(std::get<CFormattedField>(result[2])) == "after");
}

