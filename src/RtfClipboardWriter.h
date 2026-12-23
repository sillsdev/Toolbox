#pragma once

#include "FormattedField.h"
#include <map>

// Serialize the same paragraphs and cells traversed by ClipboardWriter.
class CRtfClipboardWriter
{
    struct Cell
    {
        std::vector<int> widths;
        std::string text;
    };
    std::string body, rowDefinition, cellParagraph;
    std::vector<Cell> rowCells;
    std::string fontTable = "{\\f0\\fnil Times New Roman;}";
    std::string styleTable = "{\\s0 Normal;}";
    std::map<std::string, int> fonts{{"Times New Roman", 0}};
    std::map<std::string, int> styles;
    std::set<std::string> styleNames;
    int cellBoundary = 0;
    bool inRow = false;
    bool reverseRow = false;

    std::string& Output();
    std::string FontProperties(const CMarker* marker);
    int Style(const CMarker* marker, bool paragraph, const char* generated = nullptr);

public:
    void StartParagraph(const CMarker* marker, bool rightAligned = false, int extraLineTwips = 0);
    void EndParagraph();
    void Text(const std::string& text);
    void Run(const CFormattedField& field, const CDisplayRun& run);
    void NumberPlaceholder();
    void SeparateTables();
    void StartRow(bool rightToLeft, int indent, int width);
    void StartCell(const CMarker* marker, const std::vector<int>& columns, size_t first,
        size_t span, int gap, bool rightToLeft, int extraLineTwips);
    void EndCell();
    void EndRow();
    std::string Content() const;
};
