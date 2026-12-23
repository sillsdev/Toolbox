#include "test_common.h"
#include "InterlinearLayout.h"
#include "DocxWriter.h"
#include "ClipboardWriter.h"
#include "font.h"
#include <atlbase.h>
#include "crecpos.h"
#include "obstream.h"
#include <sstream>

TEST_CASE("Formatting settings round trip custom roles")
{
    std::ostringstream data;
    Object_ostream output(data);
    auto paper = CFormattingProfile::PaperExample();
    CHECK(paper.wordGapTwips == 72);
    CHECK(paper.indentTwips == 432);
    CHECK(paper.extraLineTwips == 0);
    paper.text = "line";
    paper.translation = "meaning";
    paper.partOfSpeech = "";
    paper.tiers = {{"script", true, true, true}, {"line", false}, {"mb"}, {"ge"}};
    paper.alignMorphemes = true;
    paper.hideBreakdown = paper.hideGloss = true;
    paper.excludedMarkers = "ref meaning";
    paper.posOrder = CFormattingProfile::PosOrder::BelowGloss;
    paper.extraLineTwips = 30;
    paper.Write(output);
    std::istringstream dataIn(data.str());
    CNoteList notes;
    Object_istream input(dataIn, notes);
    CFormattingProfile saved;
    REQUIRE(saved.Read(input));
    CHECK(saved.text == "line");
    CHECK(saved.translation == "meaning");
    CHECK(saved.partOfSpeech.IsEmpty());
    CHECK(saved.hideText);
    REQUIRE(saved.tiers.size() == 4);
    CHECK(saved.tiers[0].marker == "script");
    CHECK(saved.tiers[0].italic);
    CHECK(saved.tiers[0].above);
    CHECK_FALSE(saved.tiers[1].included);
    CHECK(saved.TierRank("ge") == 3);
    CHECK(saved.alignMorphemes);
    CHECK(saved.hideBreakdown);
    CHECK(saved.hideGloss);
    CHECK(saved.excludedMarkers == "ref meaning");
    CHECK(saved.posOrder == CFormattingProfile::PosOrder::BelowGloss);
    CHECK(saved.italicBreakdown);
    CHECK(saved.extraLineTwips == 30);
    CHECK(saved.quotes == CFormattingProfile::Quotes::Single);
    CHECK(saved.referencePosition == CFormattingProfile::Reference::Above);
}

namespace {
struct ExampleProfile
{
    CLangEncSet languages{"1.0", ""};
    CMarkerSet markers{&languages};
    CMarker* reference = markers.pmkrAdd_MarkAsNew("id");
    CMarker* text = markers.pmkrAdd_MarkAsNew("tx");
    CMarker* parts = markers.pmkrAdd_MarkAsNew("mb");
    CMarker* gloss = markers.pmkrAdd_MarkAsNew("ge");
    CMarker* pos = markers.pmkrAdd_MarkAsNew("ps");
    CMarker* translation = markers.pmkrAdd_MarkAsNew("meaning");
    CFormattingProfile profile = CFormattingProfile::PaperExample();
    CRecord record{new CField(reference, "A7")};

    ExampleProfile()
    {
        profile.translation = "meaning";
        profile.reference = "id";
        profile.excludedMarkers = "id";
        CMarker_Test::SetInterlinear(text, TRUE);
        CMarker_Test::SetInterlinear(parts);
        CMarker_Test::SetInterlinear(gloss);
        CMarker_Test::SetInterlinear(pos);
        record.Add(new CField(text, "rain stops"));
        record.Add(new CField(parts, "rain stop-s"));
        record.Add(new CField(gloss, "RAIN STOP-3"));
        record.Add(new CField(pos, "N    V"));
        record.Add(new CField(text, "now"));
        record.Add(new CField(parts, "now"));
        record.Add(new CField(gloss, "NOW"));
        record.Add(new CField(translation, "It stops\nraining."));
        record.Add(new CField(translation, "'Already quoted.'"));
        record.Add(new CField(pos, "noun"));
    }
};
}

TEST_CASE_FIXTURE(ExampleProfile, "Paper profile applies only to confidently associated fields")
{
    auto result = CRecordFormatter(nullptr, nullptr, profile).Format(record);
    REQUIRE(result.size() == 5);
    const auto& words = std::get<CFormattedBundle>(result[0]);
    REQUIRE(words.size() == 2);
    CHECK(words[0].numberPlaceholder);
    CHECK_FALSE(words[1].numberPlaceholder);
    REQUIRE(words[0].tiers.size() == 2);
    CHECK(words[0].tiers[0].italic);
    CHECK_FALSE(words[0].tiers[1].italic);
    CHECK_FALSE(std::get<CFormattedBundle>(result[1]).front().numberPlaceholder);
    const auto& quoted = std::get<CFormattedField>(result[2]);
    CHECK(quoted.prefix == u8"\u2018");
    CHECK(quoted.suffix == u8"\u2019");
    CHECK(quoted.role == ExampleRole::Translation);
    CHECK(std::get<CFormattedField>(result[3]).prefix.empty());
    CHECK(std::get<CFormattedField>(result[4]).source.field == record.pfldLast());
}

TEST_CASE_FIXTURE(ExampleProfile, "Tier inclusion applies to complete examples without hiding dictionary fields")
{
    profile.hideBreakdown = profile.hideGloss = true;
    auto format = [&]() { return CRecordFormatter(nullptr, nullptr, profile).Format(record); };
    auto result = format();
    REQUIRE(result.size() == 3);
    CHECK(std::get<CFormattedField>(result.front()).role == ExampleRole::Translation);
    profile.excludedMarkers = "id meaning";
    result = format();
    REQUIRE(result.size() == 1);
    CHECK(std::get<CFormattedField>(result.front()).source.field == record.pfldLast());
    profile.referencePosition = CFormattingProfile::Reference::AfterTranslation;
    profile.excludedMarkers = "meaning";
    result = format();
    REQUIRE(result.size() == 2);
    CHECK(std::get<CFormattedField>(result.front()).role == ExampleRole::Reference);
    profile.hideGloss = false;
    result = format();
    REQUIRE(result.size() == 4);
    const auto& tiers = std::get<CFormattedBundle>(result[1]).front().tiers;
    REQUIRE(tiers.size() == 1);
    CHECK(tiers.front().role == ExampleRole::Gloss);
}

TEST_CASE_FIXTURE(ExampleProfile, "Paper profile moves complete references after repeated translations")
{
    profile.referencePosition = CFormattingProfile::Reference::AfterTranslation;
    profile.excludedMarkers.Empty();
    profile.parenthesizeReference = true;
    profile.quotes = CFormattingProfile::Quotes::Double;
    CRecordFormatter formatter(nullptr, nullptr, profile);
    auto result = formatter.Format(record);
    REQUIRE(result.size() == 6);
    CHECK(std::get<CFormattedField>(result[2]).prefix == u8"\u201c");
    const auto& moved = std::get<CFormattedField>(result[4]);
    CHECK(moved.source.field == record.pfldFirst());
    CHECK(moved.prefix == "(");
    CHECK(moved.suffix == ")");
    CHECK_FALSE(moved.StartsParagraph());
    auto clipboard = FormatClipboard(result, profile, 9360);
    CHECK(clipboard.text.find(L" (A7)") != std::wstring::npos);
    CHECK(clipboard.text.find(L"\r\n(A7)") == std::wstring::npos);
    const auto translationAt = clipboard.html.find("Already quoted.");
    const auto referenceAt = clipboard.html.find("(A7)");
    REQUIRE(translationAt != std::string::npos);
    REQUIRE(referenceAt != std::string::npos);
    CHECK(translationAt < referenceAt);
    CHECK(clipboard.html.find("</p>", translationAt) > referenceAt);
    auto range = formatter.FormatSelection(CRecPos(0, record.pfldFirst(), &record),
        CRecPos(2, record.pfldFirstWithMarker(translation), &record));
    REQUIRE(range.size() == 4);
    CHECK(std::get<CFormattedField>(range.front()).source.field == record.pfldFirst());
    CHECK(std::get<CFormattedField>(range.front()).StartsParagraph());
    CHECK(std::get<CFormattedField>(range.back()).prefix.empty());
    CHECK(record.pfldFirst()->sContents() == "A7");
}

TEST_CASE_FIXTURE(ExampleProfile, "Trailing source line breaks do not separate reference from translation")
{
    CRecord example(new CField(reference, "2 \n"));
    example.Add(new CField(text, "sun"));
    example.Add(new CField(parts, "sun"));
    example.Add(new CField(gloss, "SUN"));
    example.Add(new CField(translation, "sun, moon, and stars\n \t\n"));
    profile.referencePosition = CFormattingProfile::Reference::AfterTranslation;
    profile.excludedMarkers.Empty();
    profile.parenthesizeReference = true;
    auto result = CRecordFormatter(nullptr, nullptr, profile).Format(example);
    auto clipboard = FormatClipboard(result, profile, 9360);
    CHECK(clipboard.text.find(L"\u2018sun, moon, and stars\u2019 (2)") != std::wstring::npos);
    CHECK(clipboard.html.find("<br>") == std::string::npos);
    CHECK(clipboard.rtf.find("\\line ") == std::string::npos);
    CHECK(clipboard.rtf.find("\\u8216?sun, moon, and stars\\u8217?") != std::string::npos);
    CHECK(example.pfldLast()->sContents() == "sun, moon, and stars\n \t\n");
}

TEST_CASE_FIXTURE(ExampleProfile, "Interlinear layout wraps aligned words and retains oversized words")
{
    auto blocks = CRecordFormatter(nullptr, nullptr, profile).Format(record);
    const auto& words = std::get<CFormattedBundle>(blocks.at(0));
    auto measure = [](const CFormattedField& cell) {
        return cell.source.begin == 0 ? 100 : 200;
    };
    const int exact = profile.indentTwips + 100 + profile.wordGapTwips + 200;
    auto lines = WrapInterlinear(words, profile, exact, measure);
    REQUIRE(lines.size() == 1);
    CHECK(lines[0].width == exact);
    CHECK(lines[0].first == 0);
    CHECK(lines[0].end == 2);
    for (int width : {exact - 1, 1})
    {
        lines = WrapInterlinear(words, profile, width, measure);
        REQUIRE(lines.size() == 2);
        CHECK(lines[0].end == 1);
        CHECK(lines[1].first == 1);
        CHECK(lines[1].end == 2);
        CHECK(lines[1].width == profile.indentTwips + 200);
    }
    CHECK(WrapInterlinear({}, profile, 100).empty());
    auto measured = WrapInterlinear(words, profile, 50000);
    REQUIRE(measured.size() == 1);
    CHECK(measured[0].width > profile.indentTwips + profile.wordGapTwips);
}

TEST_CASE("Interlinear layout accounts for spanning words and widest morpheme tiers")
{
    CFormattedBundle words(1);
    auto& word = words.front();
    auto widthCell = [](int width) { return CFormattedField{{nullptr, 0, width}, {}}; };
    word.tiers.push_back(widthCell(181));
    word.morphemes = {{widthCell(60), widthCell(80)}, {widthCell(40)}};
    auto measure = [](const CFormattedField& cell) { return cell.source.end; };
    CFormattingProfile profile;
    profile.alignMorphemes = true;
    auto lines = WrapInterlinear(words, profile, 200, measure);
    REQUIRE(lines.size() == 1);
    CHECK(lines[0].width == 181);
    REQUIRE(lines[0].columns[0].size() == 2);
    CHECK(lines[0].columns[0][0] == 110);
    CHECK(lines[0].columns[0][1] == 71);
    profile.alignMorphemes = false;
    word.tiers.clear();
    lines = WrapInterlinear(words, profile, 200, measure);
    CHECK(lines[0].width == 120);
    CHECK(lines[0].columns[0].size() == 1);
}


namespace {
std::string DisplayText(const CFormattedField& field)
{
    std::string text;
    for (const auto& run : field.DisplayRuns())
        text += run.text;
    return text;
}
}

TEST_CASE_FIXTURE(ExampleProfile, "Paper profile puts original text above the table and excludes selected markers")
{
    profile.hideText = false;
    profile.separateText = profile.italicText = true;
    profile.excludedMarkers = "id meaning ge";
    auto blocks = CRecordFormatter(nullptr, nullptr, profile).Format(record);
    REQUIRE(blocks.size() == 3);
    const auto& bundle = std::get<CFormattedBundle>(blocks[0]);
    REQUIRE(bundle.size() == 2);
    REQUIRE(bundle.front().above.size() == 1);
    CHECK(bundle.back().above.empty());
    CHECK(bundle.front().above.front().italic);
    CHECK(DisplayText(bundle.front().above.front()) == "rain stops");
    REQUIRE(bundle.front().tiers.size() == 1);
    CHECK(bundle.front().tiers.front().source.field->pmkr() == parts);
    CHECK(DisplayText(std::get<CFormattedField>(blocks.back())) == "noun");
}

TEST_CASE_FIXTURE(ExampleProfile, "Paper profile only moves final parenthetical attributions when enabled")
{
    CRecord example(new CField(text, "go"));
    example.Add(new CField(parts, "go"));
    example.Add(new CField(translation, "Go (now). (Speaker (B))"));
    example.Add(new CField(translation, "'Leave.' (A)"));
    example.Add(new CField(translation, "Stay (here"));
    auto result = CRecordFormatter(nullptr, nullptr, profile).Format(example);
    CHECK(DisplayText(std::get<CFormattedField>(result.at(1))) == u8"\u2018Go (now). (Speaker (B))\u2019");
    profile.trailingAttribution = true;
    result = CRecordFormatter(nullptr, nullptr, profile).Format(example);
    CHECK(DisplayText(std::get<CFormattedField>(result.at(1))) == u8"\u2018Go (now).\u2019 (Speaker (B))");
    CHECK(DisplayText(std::get<CFormattedField>(result.at(2))) == "'Leave.' (A)");
    CHECK(DisplayText(std::get<CFormattedField>(result.at(3))) == u8"\u2018Stay (here\u2019");
    auto selected = CRecordFormatter(nullptr, nullptr, profile).FormatSelection(
        CRecPos(0, example.pfldFirst(), &example), CRecPos(2, example.pfldFirstWithMarker(translation), &example));
    CHECK(DisplayText(std::get<CFormattedField>(selected.back())) == "Go");
}

TEST_CASE_FIXTURE(ExampleProfile, "Interlinear layout preserves explicit line breaks and unequal tier lengths")
{
    CRecord example(new CField(text, "blue\nred"));
    example.Add(new CField(parts, "bright-blue\nred"));
    example.Add(new CField(gloss, "BLUE\nRED"));
    for (bool join : {false, true})
    {
        profile.joinLines = join;
        auto blocks = CRecordFormatter(nullptr, nullptr, profile).Format(example);
        REQUIRE(blocks.size() == 1);
        const auto& words = std::get<CFormattedBundle>(blocks.front());
        REQUIRE(words.size() == 2);
        CHECK(DisplayText(words.at(0).tiers.at(0)) == "bright-blue");
        CHECK(DisplayText(words.at(1).tiers.at(1)) == "RED");
        CHECK(words.at(1).tiers.at(0).source.field == example.pfldFirstWithMarker(parts));
        CHECK(WrapInterlinear(words, profile, 10000).size() == (join ? 1 : 2));
    }
    CRecord uneven(new CField(text, "two\nlines"));
    uneven.Add(new CField(parts, "one line"));
    profile.hideText = false;
    auto fields = CRecordFormatter(nullptr, nullptr, profile).Format(uneven);
    REQUIRE(fields.size() == 2);
    CHECK(DisplayText(std::get<CFormattedField>(fields[0])) == "two\nlines");
    CHECK(DisplayText(std::get<CFormattedField>(fields[1])) == "one line");
}

TEST_CASE_FIXTURE(ExampleProfile, "Interlinear layout closes affix and clitic gaps across styles")
{
    auto em = markers.pmkrAdd_MarkAsNew("em");
    CMarker_Test::SetCharacterStyle(em);
    CRecord example(new CField(text, "replay"));
    example.Add(new CField(parts, "re  - |em{play}  =  it  "));
    auto result = CRecordFormatter(nullptr, nullptr, profile).Format(example);
    const auto& cell = std::get<CFormattedBundle>(result.at(0)).at(0).tiers.at(0);
    CHECK(DisplayText(cell) == "re-play=it");
    auto runs = cell.DisplayRuns();
    REQUIRE(runs.size() == 3);
    CHECK(runs[1].style == em);
    CHECK(runs[1].text == "play");
    CHECK(example.pfldLast()->sContents() == "re  - |em{play}  =  it  ");
}

TEST_CASE("Formatting settings preserve text options and excluded markers")
{
    auto paper = CFormattingProfile::PaperExample();
    paper.hideText = false;
    paper.separateText = paper.trailingAttribution = paper.joinLines = true;
    paper.excludedMarkers = "abc xyz";
    std::ostringstream data;
    Object_ostream output(data);
    paper.Write(output);
    std::istringstream in(data.str());
    CNoteList notes;
    Object_istream input(in, notes);
    CFormattingProfile p;
    REQUIRE(p.Read(input));
    CHECK(p.separateText);
    CHECK(p.trailingAttribution);
    CHECK(p.joinLines);
    CHECK(p.excludedMarkers == "abc xyz");
}


TEST_CASE_FIXTURE(ExampleProfile, "Paper profile distinguishes ordinary glosses and respects intervening notes")
{
    auto note = markers.pmkrAdd_MarkAsNew("note");
    CRecord entry(new CField(gloss, "ordinary gloss"));
    entry.Add(new CField(reference, "reference"));
    entry.Add(new CField(note, "keep unless excluded"));
    entry.Add(new CField(text, "read"));
    entry.Add(new CField(gloss, "READ"));
    profile.excludedMarkers.Empty();
    auto complete = CRecordFormatter(nullptr, nullptr, profile).Format(entry);
    REQUIRE(complete.size() == 4);
    CHECK(std::get<CFormattedField>(complete[0]).role == ExampleRole::None);
    CHECK(std::get<CFormattedField>(complete[1]).role == ExampleRole::None);
    CHECK(std::get<CFormattedField>(complete[2]).source.field->pmkr() == note);
    profile.excludedMarkers = "note";
    auto concise = CRecordFormatter(nullptr, nullptr, profile).Format(entry);
    REQUIRE(concise.size() == 3);
    CHECK(std::get<CFormattedField>(concise[0]).role == ExampleRole::None);
    CHECK(std::get<CFormattedField>(concise[1]).role == ExampleRole::Reference);
    const auto& words = std::get<CFormattedBundle>(concise[2]);
    CHECK(words.at(0).tiers.at(0).role == ExampleRole::Gloss);
}

TEST_CASE_FIXTURE(ExampleProfile, "DOCX packages formatted records as an editable document")
{
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    REQUIRE(SUCCEEDED(init));
    struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
    CDocxWriter writer;
    CRecord heading(new CField(gloss, u8"Rain & sky <test> \u2014 caf\u00e9"));
    writer.Append(CRecordFormatter(nullptr).Format(heading), profile);
    writer.Append(CRecordFormatter(nullptr, nullptr, profile).Format(record), profile);
    CComPtr<IStream> stream;
    REQUIRE(SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)));
    REQUIRE(writer.Write(nullptr) == E_POINTER);
    REQUIRE(writer.Write(stream) == S_OK);
    STATSTG info{};
    REQUIRE(SUCCEEDED(stream->Stat(&info, STATFLAG_NONAME)));
    REQUIRE(info.cbSize.LowPart > 100);
    REQUIRE(SUCCEEDED(stream->Seek({}, STREAM_SEEK_SET, nullptr)));
    std::string bytes(info.cbSize.LowPart, '\0');
    REQUIRE(stream->Read(bytes.data(), info.cbSize.LowPart, nullptr) == S_OK);
    CHECK(bytes.substr(0, 2) == "PK");
    CHECK(bytes.find("word/document.xml") != std::string::npos);
    CHECK(bytes.find("[Content_Types].xml") != std::string::npos);
    CHECK(bytes.find("_rels/.rels") != std::string::npos);
}

TEST_CASE_FIXTURE(ExampleProfile, "Formatted clipboard HTML offsets count UTF-8 bytes and text preserves paragraphs")
{
    auto note = markers.pmkrAdd_MarkAsNew("note");
    CRecord heading(new CField(note, u8"Rain & sky <test>\ncaf\u00e9 \U0001f30d"));
    auto result = CRecordFormatter(nullptr).Format(heading);
    auto clipboard = FormatClipboard(result, profile, 9360);
    auto offset = [&](const std::string& label) {
        return std::stoul(clipboard.html.substr(clipboard.html.find(label) + label.size(), 10));
    };
    const auto first = offset("StartFragment:");
    const auto last = offset("EndFragment:");
    CHECK(offset("StartHTML:") == clipboard.html.find("<html>"));
    CHECK(offset("EndHTML:") == clipboard.html.size());
    CHECK(first == clipboard.html.find("<!--StartFragment-->") + 20);
    CHECK(last == clipboard.html.find("<!--EndFragment-->"));
    auto fragment = clipboard.html.substr(first, last - first);
    CHECK(clipboard.html.find("p.Tbxnote{mso-style-name:\"Tbx note\";mso-style-type:paragraph;") < first);
    CHECK(fragment.find("class=\"Tbxnote\"") != std::string::npos);
    CHECK(fragment.find("data-ccp-parastyle=\"Tbx note\" data-ccp-parastyle-defn=") != std::string::npos);
    CHECK(fragment.find("Rain &amp; sky &lt;test&gt;<br>") != std::string::npos);
    CHECK(fragment.find(u8"caf\u00e9 \U0001f30d") != std::string::npos);
    CHECK(clipboard.text == L"Rain & sky <test>\r\ncaf\u00e9 \U0001f30d");
    CHECK(clipboard.rtf.find("{\\rtf1") == 0);
    CHECK(clipboard.rtf.find("Rain & sky <test>\\line caf\\u233? \\u-10180?\\u-8435?") != std::string::npos);

    const auto blocks = CRecordFormatter(nullptr, nullptr, profile).Format(record);
    auto formatted = FormatClipboard(blocks, profile, 9360);
    CHECK(formatted.html.find("<table dir=\"ltr\"") != std::string::npos);
    CHECK(formatted.html.find("<col width=\"") != std::string::npos);
    CHECK(formatted.html.find("padding-left:0.75pt;padding-right:0.75pt;") != std::string::npos);
    const auto lines = WrapInterlinear(std::get<CFormattedBundle>(blocks.front()), profile, 9280,
        LegacyText::ConvertToUnicode);
    REQUIRE_FALSE(lines.empty());
    REQUIRE(lines.front().columns.size() > 1);
    const int width = lines.front().columns.front().front() + profile.wordGapTwips;
    const auto pixels = std::to_string((width + 14) / 15);
    const auto contentPixels = std::to_string((width - 30 + 14) / 15);
    CHECK(formatted.html.find("<col width=\"" + pixels + "\"") != std::string::npos);
    CHECK(formatted.html.find("<td dir=\"ltr\" colspan=\"1\" width=\"" + contentPixels + "\"") != std::string::npos);
    const int cssWidth = __max(15, width - 30 - 270);
    const auto cssPoints = std::to_string(cssWidth / 20) + "." +
        std::to_string(100 + (cssWidth % 20) * 5).substr(1) + "pt";
    CHECK(formatted.html.find("style=\"width:" + cssPoints + ";border:none;padding:0;") != std::string::npos);
    CHECK(formatted.html.find("nowrap=\"nowrap\"") != std::string::npos);
    CHECK(formatted.html.find("font-style:italic;") != std::string::npos);
    CHECK(formatted.html.find("p.Tbxmb{mso-style-name:\"Tbx mb\";mso-style-type:paragraph;") != std::string::npos);
    CHECK(formatted.html.find("class=\"Tbxmb\"") != std::string::npos);
    CHECK(formatted.html.find("p.Tbxge{mso-style-name:\"Tbx ge\";mso-style-type:paragraph;") != std::string::npos);
    CHECK(formatted.html.find("class=\"Tbxge\"") != std::string::npos);
    CHECK(formatted.html.find("p.TbxExampleNumber{mso-style-name:\"Tbx Example Number\";mso-style-type:paragraph;") != std::string::npos);
    CHECK(formatted.html.find("class=\"TbxExampleNumber\"") != std::string::npos);
    CHECK(formatted.html.find("data-ccp-parastyle=\"Tbx Example Number\" data-ccp-parastyle-defn=") != std::string::npos);
    CHECK(formatted.rtf.find("{\\stylesheet") != std::string::npos);
    CHECK(formatted.rtf.find("Tbx mb;") != std::string::npos);
    CHECK(formatted.rtf.find("Tbx ge;") != std::string::npos);
    CHECK(formatted.rtf.find("ExampleMb;") == std::string::npos);
    CHECK(formatted.rtf.find("ExampleGe;") == std::string::npos);
    CHECK(formatted.rtf.find("\\trowd\\trgaph0") != std::string::npos);
    CHECK(formatted.rtf.find("\\intbl") != std::string::npos);
    CHECK(formatted.text.find(L"rain\tstop-s") != std::wstring::npos);
    CHECK(formatted.text.find(L"RAIN\tSTOP-3") != std::wstring::npos);
    CHECK(formatted.text.find(L"\u2018It stops\r\nraining.\u2019") != std::wstring::npos);

    auto selected = CRecordFormatter(nullptr).FormatSelection(CRecPos(5, heading.pfldFirst(), &heading),
        CRecPos(10, heading.pfldFirst(), &heading));
    CHECK(FormatClipboard(selected, profile, 9360).text == L"& sky");
}

TEST_CASE_FIXTURE(ExampleProfile, "Formatted clipboard HTML and RTF include named style font properties")
{
    auto note = markers.pmkrAdd_MarkAsNew("note");
    auto em = markers.pmkrAdd_MarkAsNew("em");
    CMarker_Test::SetCharacterStyle(em);
    CFontDef paragraphFont("Arial", 14, TRUE), characterFont("Courier New", 11, TRUE);
    paragraphFont.plf()->lfWeight = FW_BOLD;
    characterFont.plf()->lfItalic = TRUE;
    note->SetFont(&paragraphFont);
    em->SetFont(&characterFont);
    CRecord example(new CField(note, "Before |em{inside} after"));
    const auto clipboard = FormatClipboard(CRecordFormatter(nullptr).Format(example), profile, 9360);
    const auto& rtf = clipboard.rtf;

    const auto& html = clipboard.html;
    CHECK(html.find("p.Tbxnote{mso-style-name:\"Tbx note\";mso-style-type:paragraph;font-family:'Arial';font-weight:bold;") != std::string::npos);
    CHECK(html.find("span.Tbxem{mso-style-name:\"Tbx em\";mso-style-type:character;font-family:'Courier New';") != std::string::npos);
    CHECK(html.find("<p dir=\"ltr\" class=\"Tbxnote\" style=") != std::string::npos);
    CHECK(html.find("<span dir=\"ltr\" class=\"Tbxem\" style=") != std::string::npos);
    CHECK(html.find("mso-bidi-font-family:'Arial';mso-fareast-font-family:'Arial';") != std::string::npos);
    CHECK(html.find("mso-bidi-font-family:'Courier New';mso-fareast-font-family:'Courier New';") != std::string::npos);
    CHECK(html.find("mso-bidi-font-size:") != std::string::npos);
    const auto paraReference = html.find("data-ccp-parastyle=\"Tbx note\"");
    REQUIRE(paraReference != std::string::npos);
    const auto paraDefinition = html.find("data-ccp-parastyle-defn=", paraReference);
    REQUIRE(paraDefinition != std::string::npos);
    CHECK(paraDefinition == html.rfind("data-ccp-parastyle-defn="));
    CHECK(html.find("469775450,&quot;Tbx note&quot;", paraDefinition) != std::string::npos);
    CHECK(html.find("469777841,&quot;Arial&quot;", paraDefinition) != std::string::npos);
    CHECK(html.find("134224900,&quot;true&quot;", paraDefinition) != std::string::npos);
    const auto charReference = html.find("data-ccp-charstyle=\"Tbx em\"");
    REQUIRE(charReference != std::string::npos);
    const auto charDefinition = html.find("data-ccp-charstyle-defn=", charReference);
    REQUIRE(charDefinition != std::string::npos);
    CHECK(charDefinition == html.rfind("data-ccp-charstyle-defn="));
    CHECK(html.find("469775450,&quot;Tbx em&quot;", charDefinition) != std::string::npos);
    CHECK(html.find("469777841,&quot;Courier New&quot;", charDefinition) != std::string::npos);
    CHECK(html.find("data-ccp-parastyle=\"Tbx note\" data-ccp-charstyle=\"Tbx em\"") != std::string::npos);

    const auto paragraphStart = rtf.find("\\snext1\\rtlch\\fcs1\\af1");
    const auto paragraphEnd = rtf.find(" Tbx note;", paragraphStart);
    REQUIRE(paragraphStart != std::string::npos);
    REQUIRE(paragraphEnd != std::string::npos);
    const auto paragraphProperties = rtf.substr(paragraphStart + 7, paragraphEnd - paragraphStart - 7);
    CHECK(paragraphProperties.find("\\rtlch\\fcs1\\af1\\afs") == 0);
    CHECK(paragraphProperties.find("\\ltrch\\fcs0\\f1\\fs") != std::string::npos);
    CHECK(paragraphProperties.find("\\dbch\\af1") != std::string::npos);
    CHECK(paragraphProperties.find("\\fs") != std::string::npos);
    CHECK(rtf.find("\\pard\\plain\\s1" + paragraphProperties) != std::string::npos);

    const auto characterStart = rtf.find("\\additive\\rtlch\\fcs1\\af2");
    const auto characterEnd = rtf.find(" Tbx em;", characterStart);
    REQUIRE(characterStart != std::string::npos);
    REQUIRE(characterEnd != std::string::npos);
    const auto characterProperties = rtf.substr(characterStart + 9, characterEnd - characterStart - 9);
    CHECK(characterProperties.find("\\rtlch\\fcs1\\af2\\afs") == 0);
    CHECK(characterProperties.find("\\ltrch\\fcs0\\f2\\fs") != std::string::npos);
    CHECK(characterProperties.find("\\fs") != std::string::npos);
    CHECK(rtf.find("{\\cs2" + characterProperties) != std::string::npos);
}

