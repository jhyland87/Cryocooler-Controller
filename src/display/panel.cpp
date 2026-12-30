/**
 * @file panel.cpp
 * @brief The ST7789V panel, its text canvas and the drawing helpers.
 */

#include <SPI.h>

#include "display_internal.h"
#include "pin_config.h"
#include "spi_device.h"

namespace display {

static constexpr uint16_t PANEL_WIDTH        = 240;  // native portrait size
static constexpr uint16_t PANEL_HEIGHT       = 320;
static constexpr uint8_t  ROTATION_LANDSCAPE = 1;

static constexpr SpiChipSelect sPanelChipSelect(DISP_CS_PIN);

Adafruit_ST7789 sPanel(&SPI, sPanelChipSelect.chipSelectId(), DISP_DC_PIN, DISP_RST_PIN);

// 1-bit scratch area every text cell is rendered into before it is sent
static constexpr int16_t CANVAS_WIDTH  = SCREEN_WIDTH;
static constexpr int16_t CANVAS_HEIGHT = 48;
static GFXcanvas1* sCanvas = nullptr;

/** One register write with its parameter bytes. */
struct PanelCommand {
    uint8_t command;
    uint8_t length;
    uint8_t data[5];
};

// Phoenix 109921 section 7 settings the generic ST7789 init leaves at their
// defaults (gamma tables are left at the controller's defaults).
static constexpr PanelCommand PANEL_SETTINGS[] = {
    {0xB2, 5, {0x0C, 0x0C, 0x00, 0x33, 0x33}},  // porch control
    {0xB7, 1, {0x35}},                    // gate control
    {0xBB, 1, {0x2B}},                    // VCOM
    {0xC0, 1, {0x2C}},                    // LCM control
    {0xC2, 1, {0x01}},                    // VDV / VRH enable
    {0xC3, 1, {0x11}},                    // VRH
    {0xC4, 1, {0x20}},                    // VDV
    {0xC6, 1, {0x0F}},                    // frame rate 60 Hz
    {0xD0, 2, {0xA4, 0xA1}},              // power control 1
    {0x20, 0, {}},                        // INVOFF: the panel is not inverted
};

/** Applies PANEL_SETTINGS after the library's own init. */
static void applyPanelSettings() {
    for (const PanelCommand& entry : PANEL_SETTINGS) {
        sPanel.sendCommand(entry.command, entry.data, entry.length);
    }
}

void initPanel() {
    sPanel.init(PANEL_WIDTH, PANEL_HEIGHT);
    applyPanelSettings();
    sPanel.setRotation(ROTATION_LANDSCAPE);
    sPanel.setTextWrap(false);
    sPanel.fillScreen(COLOUR_BACKGROUND);
}

bool initCanvas() {
    if (sCanvas == nullptr) { sCanvas = new GFXcanvas1(CANVAS_WIDTH, CANVAS_HEIGHT); }
    if (sCanvas == nullptr || sCanvas->getBuffer() == nullptr) { return false; }
    sCanvas->setTextWrap(false);
    return true;
}

bool hasCanvas() { return sCanvas != nullptr; }

// ─── Text cells ───────────────────────────────────────────────────────────────

/** Sends the top-left @p box sized part of the canvas to the panel in two colours. */
static void blitCanvas(const Rect& box, uint16_t colour, uint16_t background) {
    static uint16_t rowPixels[CANVAS_WIDTH];
    const uint8_t* bitmap      = sCanvas->getBuffer();
    const size_t   bytesPerRow = (CANVAS_WIDTH + 7) / 8;

    sPanel.startWrite();
    sPanel.setAddrWindow(box.xPx, box.yPx, box.widthPx, box.heightPx);
    for (int16_t row = 0; row < box.heightPx; ++row) {
        const uint8_t* rowBits = bitmap + row * bytesPerRow;
        for (int16_t column = 0; column < box.widthPx; ++column) {
            const bool lit = (rowBits[column >> 3] & (0x80 >> (column & 7))) != 0;
            rowPixels[column] = lit ? colour : background;
        }
        sPanel.writePixels(rowPixels, box.widthPx);
    }
    sPanel.endWrite();
}


/** Draws @p text into the cell if it differs from what is shown. @return true if drawn. */
bool updateCell(TextCell& cell, const char* text, uint16_t colour,
                uint16_t background) {
    if (cell.drawn && cell.shownColour == colour && cell.shownBackground == background &&
        strncmp(cell.shown, text, CELL_TEXT_LENGTH - 1) == 0) {
        return false;
    }

    int16_t  boundsX = 0, boundsY = 0;
    uint16_t boundsWidth = 0, boundsHeight = 0;
    sCanvas->fillScreen(0);
    sCanvas->setFont(cell.font);
    sCanvas->setTextSize(cell.textSize);
    // vertical position from a digit, so the baseline does not move with the text
    sCanvas->getTextBounds("0", 0, 0, &boundsX, &boundsY, &boundsWidth, &boundsHeight);
    const int16_t cursorY = (cell.box.heightPx - static_cast<int16_t>(boundsHeight)) / 2 - boundsY;
    sCanvas->getTextBounds(text, 0, 0, &boundsX, &boundsY, &boundsWidth, &boundsHeight);
    const int16_t spare = cell.box.widthPx - static_cast<int16_t>(boundsWidth);
    int16_t cursorX = -boundsX;
    if (cell.align == Align::Centre) { cursorX += spare / 2; }
    if (cell.align == Align::Right)  { cursorX += spare; }
    sCanvas->setCursor(cursorX, cursorY);
    sCanvas->setTextColor(1);
    sCanvas->print(text);
    blitCanvas(cell.box, colour, background);

    strlcpy(cell.shown, text, sizeof(cell.shown));
    cell.shownColour     = colour;
    cell.shownBackground = background;
    cell.drawn           = true;
    return true;
}

/** Prints a fixed label straight to the panel in the built-in font. */
void drawLabel(int16_t xPx, int16_t yPx, const char* text, uint16_t colour,
               uint8_t textSize) {
    sPanel.setFont(nullptr);
    sPanel.setTextSize(textSize);
    sPanel.setTextColor(colour);
    sPanel.setCursor(xPx, yPx);
    sPanel.print(text);
}

/** "%.1f"-style formatting that shows a missing (NaN) reading as dashes. */
void formatReading(char* text, size_t length, const char* format, float value) {
    if (isnan(value)) {
        strlcpy(text, "--", length);
        return;
    }
    snprintf(text, length, format, static_cast<double>(value));
}

/** Formats a duration as HH:MM:SS. */
void formatDuration(char* text, size_t length, uint32_t durationMs) {
    const uint32_t seconds = durationMs / 1000;
    snprintf(text, length, "%02lu:%02lu:%02lu",
             static_cast<unsigned long>(seconds / 3600),
             static_cast<unsigned long>((seconds / 60) % 60),
             static_cast<unsigned long>(seconds % 60));
}

} // namespace display
