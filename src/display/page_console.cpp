/**
 * @file page_console.cpp
 * @brief Console page: the newest lines of the firmware log, wrapped to the screen.
 */

#include "display_internal.h"

namespace display {

static constexpr uint8_t  ROW_COUNT     = 17;
static constexpr uint8_t  ROW_COLUMNS   = 52;   // characters across the screen
static constexpr int16_t  ROW_TOP_PX    = 29;
static constexpr int16_t  ROW_PITCH_PX  = 10;
static constexpr int16_t  ROW_LEFT_PX   = 4;

static TextCell sRowCells[ROW_COUNT];
static char     sRows[ROW_COUNT][ROW_COLUMNS + 1];
static uint16_t sRowColours[ROW_COUNT];
static uint32_t sLogSignature = 0;
static bool     sRowsBuilt    = false;

/** @return true if @p text holds @p word, ignoring case. @p word is lower case. */
static bool containsWord(const char* text, const char* word) {
    const size_t wordLength = strlen(word);
    for (const char* start = text; *start != '\0'; ++start) {
        size_t matched = 0;
        while (matched < wordLength && tolower(static_cast<unsigned char>(start[matched])) == word[matched]) {
            ++matched;
        }
        if (matched == wordLength) { return true; }
    }
    return false;
}

/** Colour by what the line says, as the web console does. */
static uint16_t lineColour(const char* text) {
    // checked first: the echoed command may itself hold a word like "fault"
    if (containsWord(text, "[commands] received >")) { return COLOUR_ACCENT; }
    if (containsWord(text, "[err]") || containsWord(text, "error") || containsWord(text, "fail") ||
        containsWord(text, "fault")) {
        return COLOUR_RED;
    }
    if (containsWord(text, "warn") || containsWord(text, "timeout")) { return COLOUR_AMBER; }
    if (containsWord(text, "[ok]") || containsWord(text, "success") || containsWord(text, "complete")) {
        return COLOUR_GREEN;
    }
    return COLOUR_TEXT;
}

/** Length of a log line without its line ending. */
static size_t printableLength(const char* text) {
    size_t length = strlen(text);
    while (length > 0 && (text[length - 1] == '\n' || text[length - 1] == '\r')) { --length; }
    return length;
}

/** A number that changes whenever a line is added to the log. */
static uint32_t logSignature() {
    const uint8_t count = logger::count();
    if (count == 0) { return 0; }
    const logger::Entry& newest = logger::get(count - 1);
    uint32_t signature = newest.ms * 31u + count;
    for (const char* character = newest.text; *character != '\0'; ++character) {
        signature = signature * 31u + static_cast<uint8_t>(*character);
    }
    return signature | 1u;
}

/** Fills the rows from the bottom with the newest lines, wrapping long ones. */
static void buildRows() {
    uint8_t row = ROW_COUNT;
    for (uint8_t entryIndex = logger::count(); entryIndex > 0 && row > 0; --entryIndex) {
        const char*    text   = logger::get(entryIndex - 1).text;
        const size_t   length = printableLength(text);
        const uint16_t colour = lineColour(text);
        for (uint8_t chunk = display_ui::wrappedRowCount(length, ROW_COLUMNS); chunk > 0 && row > 0; --chunk) {
            const size_t start = static_cast<size_t>(chunk - 1) * ROW_COLUMNS;
            const size_t taken = length - start < ROW_COLUMNS ? length - start : ROW_COLUMNS;
            --row;
            memcpy(sRows[row], text + start, taken);
            sRows[row][taken] = '\0';
            sRowColours[row]  = colour;
        }
    }
    while (row > 0) { sRows[--row][0] = '\0'; }
}

static void refreshConsole(uint32_t /*nowMs*/) {
    if (&currentPageDef() != &CONSOLE_PAGE) { return; }
    const uint32_t signature = logSignature();
    if (sRowsBuilt && signature == sLogSignature) { return; }
    sLogSignature = signature;
    sRowsBuilt    = true;
    buildRows();
}

static bool stepRow(uint8_t row) {
    return updateCell(sRowCells[row], sRows[row], sRowColours[row]);
}

static constexpr DrawStep CONSOLE_STEPS[] = {
    {stepRow, 0},  {stepRow, 1},  {stepRow, 2},  {stepRow, 3},  {stepRow, 4},  {stepRow, 5},
    {stepRow, 6},  {stepRow, 7},  {stepRow, 8},  {stepRow, 9},  {stepRow, 10}, {stepRow, 11},
    {stepRow, 12}, {stepRow, 13}, {stepRow, 14}, {stepRow, 15}, {stepRow, 16},
};
static_assert(sizeof(CONSOLE_STEPS) / sizeof(CONSOLE_STEPS[0]) == ROW_COUNT, "one step per row");

static void setupConsole() {
    for (uint8_t row = 0; row < ROW_COUNT; ++row) {
        sRowCells[row] = {{ROW_LEFT_PX, static_cast<int16_t>(ROW_TOP_PX + row * ROW_PITCH_PX),
                           ROW_COLUMNS * GLYPH_WIDTH, ROW_PITCH_PX},
                          nullptr, 1, Align::Left};
        sRowColours[row] = COLOUR_TEXT;
    }
}

static void invalidateConsole() {
    for (TextCell& cell : sRowCells) { cell.drawn = false; }
    sRowsBuilt = false;
}

/** Tab icon: a terminal window with a prompt. */
static void drawConsoleIcon(Point centre, uint16_t colour, uint16_t background) {
    sPanel.fillRoundRect(centre.xPx - 12, centre.yPx - 10, 24, 20, 3, colour);
    sPanel.fillRect(centre.xPx - 10, centre.yPx - 5, 20, 13, background);   // below the title bar
    for (int16_t thickness = 0; thickness < 2; ++thickness) {               // ">"
        sPanel.drawLine(centre.xPx - 7 + thickness, centre.yPx - 2, centre.xPx - 4 + thickness,
                        centre.yPx + 1, colour);
        sPanel.drawLine(centre.xPx - 4 + thickness, centre.yPx + 1, centre.xPx - 7 + thickness,
                        centre.yPx + 4, colour);
    }
    sPanel.fillRect(centre.xPx, centre.yPx + 3, 6, 2, colour);              // "_"
}

const PageDef CONSOLE_PAGE = {
    drawConsoleIcon, setupConsole, nullptr, refreshConsole, invalidateConsole, nullptr,
    CONSOLE_STEPS, countOf(CONSOLE_STEPS), nullptr, nullptr, nullptr, nullptr,
};

} // namespace display
