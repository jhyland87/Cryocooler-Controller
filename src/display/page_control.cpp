/**
 * @file page_control.cpp
 * @brief Control page: command buttons and the drive output slider.
 */

#include "display_internal.h"
#include "amplifier.h"
#include "commands.h"
#include "config.h"
#include "tick.h"

namespace display {

static constexpr uint32_t CONFIRM_MS    = 3000;  // second tap of a confirmed button
static constexpr uint32_t REPLY_SHOW_MS = 4000;

/** A touch button that runs a console command when it is released. */
struct Button {
    Rect        box;
    const char* label;          // "\n" splits it over two lines
    const char* command;
    uint16_t    colour;
    bool        confirm;        // needs a second tap within CONFIRM_MS
    int8_t      shownLook;      // ButtonLook drawn; -1 = not drawn yet
};

enum ButtonLook : int8_t { BUTTON_IDLE, BUTTON_PRESSED, BUTTON_ARMED };

static constexpr uint8_t BUTTON_COUNT = 7;
static Button sButtons[BUTTON_COUNT] = {
    {{8, 30, 96, 36},    "START",        "start",         COLOUR_GREEN,  false, -1},
    {{112, 30, 96, 36},  "STOP",         "stop",          COLOUR_AMBER,  false, -1},
    {{216, 30, 96, 36},  "OFF",          "off",           COLOUR_RED,    false, -1},
    {{8, 70, 96, 40},    "CLEAR\nFAULT", "clear fault",   COLOUR_COLD,   false, -1},
    {{112, 70, 96, 40},  "REBOOT",       "reboot",        COLOUR_DIM,    true,  -1},
    {{216, 70, 96, 40},  "SHUT\nDOWN",   "shutdown",      COLOUR_DIM,    true,  -1},
    {{248, 132, 64, 38}, "AUTO",         "set vout auto", COLOUR_ACCENT, false, -1},
};

static constexpr Rect    SLIDER_ZONE      = {4, 132, 236, 38};   // touch area, redrawn as one
static constexpr Rect    SLIDER_TRACK     = {24, 147, 196, 8};
static constexpr int16_t SLIDER_KNOB_PX   = 10;                  // knob radius
static constexpr uint8_t BUTTON_RADIUS_PX = 6;

static TextCell sSliderValueCell = {{110, 114, 202, 16}, nullptr, 2, Align::Right};
static TextCell sControlNoteCell = {{8, 176, 304, 10}, nullptr, 1, Align::Left};

static int8_t   sPressedButton  = -1;
static int8_t   sArmedButton    = -1;    // confirmed button waiting for its second tap
static uint32_t sArmedUntilMs   = 0;
static bool     sSliderDragging = false;
static uint8_t  sSliderPending  = 0;     // value under the finger, percent
static int16_t  sSliderShown    = -1;    // percent drawn; -1 = not drawn yet
static char     sReply[CELL_TEXT_LENGTH] = "";
static uint32_t sReplyUntilMs   = 0;
static bool     sReplyShown     = false;

static void drawControlStatic() {
    drawLabel(8, 118, "DRIVE OUTPUT", COLOUR_DIM);
    drawLabel(8, 190, "Drag and release to set. AUTO hands back control.", COLOUR_GREY);
}

static bool stepButton(uint8_t buttonIndex) {
    Button& button = sButtons[buttonIndex];
    int8_t look = BUTTON_IDLE;
    if (sArmedButton == buttonIndex) { look = BUTTON_ARMED; }
    if (sPressedButton == buttonIndex) { look = BUTTON_PRESSED; }
    if (button.shownLook == look) { return false; }
    sPanel.fillRoundRect(button.box.xPx, button.box.yPx, button.box.widthPx, button.box.heightPx,
                         BUTTON_RADIUS_PX, look == BUTTON_IDLE ? button.colour : COLOUR_TEXT);

    // up to two lines, each centred
    const char* label     = look == BUTTON_ARMED ? "SURE?" : button.label;
    const char* lineBreak = strchr(label, '\n');
    const int16_t lineHeightPx = GLYPH_HEIGHT * 2 + 2;
    const int16_t lineCount    = lineBreak == nullptr ? 1 : 2;
    int16_t lineY = button.box.yPx + (button.box.heightPx - lineCount * lineHeightPx + 2) / 2;
    while (label != nullptr) {
        char line[12];
        const size_t length = lineBreak == nullptr ? strlen(label)
                                                   : static_cast<size_t>(lineBreak - label);
        snprintf(line, sizeof(line), "%.*s", static_cast<int>(length), label);
        const int16_t lineWidthPx = static_cast<int16_t>(strlen(line)) * GLYPH_WIDTH * 2;
        drawLabel(button.box.xPx + (button.box.widthPx - lineWidthPx) / 2, lineY, line,
                  COLOUR_BACKGROUND, 2);
        label     = lineBreak == nullptr ? nullptr : lineBreak + 1;
        lineBreak = nullptr;
        lineY    += lineHeightPx;
    }
    button.shownLook = look;
    return true;
}

/** Percent the slider shows: the finger while dragging, else the drive level. */
static uint8_t sliderValue() {
    if (sSliderDragging) { return sSliderPending; }
    const float fraction =
        amplifier::hasVoutOverride() ? amplifier::getVoutOverride() : driveFraction();
    return static_cast<uint8_t>(lroundf(clampTo(fraction, 0.0f, 1.0f) * 100.0f));
}

static bool stepSlider(uint8_t /*unused*/) {
    const uint8_t percent = sliderValue();
    if (percent == sSliderShown) { return false; }
    const int16_t filledPx = SLIDER_TRACK.widthPx * percent / 100;
    const int16_t knobX    = SLIDER_TRACK.xPx + filledPx;
    const int16_t knobY    = SLIDER_TRACK.yPx + SLIDER_TRACK.heightPx / 2;
    sPanel.fillRect(SLIDER_ZONE.xPx, SLIDER_ZONE.yPx, SLIDER_ZONE.widthPx, SLIDER_ZONE.heightPx,
                    COLOUR_BACKGROUND);
    sPanel.fillRoundRect(SLIDER_TRACK.xPx, SLIDER_TRACK.yPx, SLIDER_TRACK.widthPx,
                         SLIDER_TRACK.heightPx, SLIDER_TRACK.heightPx / 2, COLOUR_PANEL);
    sPanel.fillRoundRect(SLIDER_TRACK.xPx, SLIDER_TRACK.yPx, filledPx, SLIDER_TRACK.heightPx,
                         SLIDER_TRACK.heightPx / 2, COLOUR_ACCENT);
    sPanel.fillCircle(knobX, knobY, SLIDER_KNOB_PX, COLOUR_TEXT);
    sPanel.fillCircle(knobX, knobY, SLIDER_KNOB_PX - 4, COLOUR_ACCENT);
    sSliderShown = percent;
    return true;
}

static bool stepSliderValue(uint8_t /*unused*/) {
    const uint8_t percent = sliderValue();
    char text[CELL_TEXT_LENGTH];
    snprintf(text, sizeof(text), "%u%%  %.0f V", static_cast<unsigned>(percent),
             static_cast<double>(AMPLIFIER_MAX_VOLTAGE_VAC * percent / 100.0f));
    return updateCell(sSliderValueCell, text, sSliderDragging ? COLOUR_AMBER : COLOUR_TEXT);
}

static bool stepControlNote(uint8_t /*unused*/) {
    if (sArmedButton >= 0) {
        return updateCell(sControlNoteCell, "Tap the button again to confirm", COLOUR_AMBER);
    }
    if (sReplyShown) { return updateCell(sControlNoteCell, sReply, COLOUR_TEXT); }
    if (amplifier::hasVoutOverride()) {
        return updateCell(sControlNoteCell, "Manual drive level (AUTO to release)", COLOUR_AMBER);
    }
    return updateCell(sControlNoteCell, "Drive level set by the state machine", COLOUR_DIM);
}

/** Keeps the last "[OK] ..." or "[ERR] ..." line a command printed. */
class ReplyCapture : public Print {
public:
    size_t write(uint8_t character) override {
        if (character == '\r') { return 1; }
        if (character != '\n') {
            if (lineLength_ < sizeof(line_) - 1) { line_[lineLength_++] = static_cast<char>(character); }
            return 1;
        }
        line_[lineLength_] = '\0';
        lineLength_ = 0;
        if (strncmp(line_, "[OK]", 4) == 0 || strncmp(line_, "[ERR]", 5) == 0) {
            strlcpy(reply_, line_, sizeof(reply_));
        }
        return 1;
    }

    /** @return The reply line, or "" if the command printed none. */
    const char* reply() const { return reply_; }

private:
    char   line_[96]                = "";
    char   reply_[CELL_TEXT_LENGTH] = "";
    size_t lineLength_              = 0;
};

/** Runs a console command, exactly as if it was typed, and shows its reply. */
static void runCommand(const char* line) {
    ReplyCapture capture;
    commands::processWebLine(line, capture);
    strlcpy(sReply, capture.reply(), sizeof(sReply));
    sReplyUntilMs = tick::nowMs() + REPLY_SHOW_MS;
    sReplyShown   = true;
    _Log.printf("Touch command '%s': %s\n", line, sReply);
}

static constexpr DrawStep CONTROL_STEPS[] = {
    {stepButton, 0}, {stepButton, 1}, {stepButton, 2}, {stepButton, 3},
    {stepButton, 4}, {stepButton, 5}, {stepButton, 6},
    {stepSlider, 0}, {stepSliderValue, 0}, {stepControlNote, 0},
};

static void expireControl(uint32_t nowMs) {
    if (sReplyShown && static_cast<int32_t>(nowMs - sReplyUntilMs) >= 0) { sReplyShown = false; }
    if (sArmedButton >= 0 && static_cast<int32_t>(nowMs - sArmedUntilMs) >= 0) { sArmedButton = -1; }
}

static void invalidateControl() {
    sSliderValueCell.drawn = false;
    sControlNoteCell.drawn = false;
    for (Button& button : sButtons) { button.shownLook = -1; }
    sSliderShown = -1;
}

/** @return true when the press landed on a button or the slider. */
static bool pressControl(Point position) {
    for (uint8_t buttonIndex = 0; buttonIndex < BUTTON_COUNT; ++buttonIndex) {
        if (sButtons[buttonIndex].box.contains(position)) { sPressedButton = buttonIndex; }
    }
    if (SLIDER_ZONE.contains(position)) {
        sSliderDragging = true;
        sSliderPending  = display_ui::sliderPercent(position.xPx, SLIDER_TRACK.xPx,
                                                    SLIDER_TRACK.widthPx);
    }
    return sPressedButton >= 0 || sSliderDragging;
}

static void dragControl(Point position) {
    if (sSliderDragging) {
        sSliderPending = display_ui::sliderPercent(position.xPx, SLIDER_TRACK.xPx,
                                                   SLIDER_TRACK.widthPx);
    }
    // sliding off a button cancels it
    if (sPressedButton >= 0 && !sButtons[sPressedButton].box.contains(position)) {
        sPressedButton = -1;
    }
}

static void releaseControl() {
    if (sPressedButton >= 0) {
        const int8_t released = sPressedButton;
        const bool   armed    = (sArmedButton == released);
        sPressedButton = -1;
        sArmedButton   = -1;
        if (sButtons[released].confirm && !armed) {
            sArmedButton  = released;
            sArmedUntilMs = tick::nowMs() + CONFIRM_MS;
        } else {
            runCommand(sButtons[released].command);
        }
    }
    if (sSliderDragging) {
        char line[24];
        snprintf(line, sizeof(line), "set vout %u%%", static_cast<unsigned>(sSliderPending));
        runCommand(line);
        sSliderDragging = false;
    }
}

static void leaveControl() {
    sPressedButton  = -1;
    sArmedButton    = -1;
    sSliderDragging = false;
}

const PageDef CONTROL_PAGE = {
    "CTRL", nullptr, nullptr, expireControl, invalidateControl, drawControlStatic,
    CONTROL_STEPS, countOf(CONTROL_STEPS), pressControl, dragControl, releaseControl, leaveControl,
};

} // namespace display
