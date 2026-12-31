/**
 * @file page_control.cpp
 * @brief Control page: command buttons and the drive, fan and pump sliders.
 */

#include "display_internal.h"
#include "amplifier.h"
#include "commands.h"
#include "config.h"
#include "cooling.h"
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

static constexpr uint8_t BUTTON_COUNT = 9;
static Button sButtons[BUTTON_COUNT] = {
    {{8, 28, 96, 28},    "START",        "start",                 COLOUR_GREEN,  false, -1},
    {{112, 28, 96, 28},  "STOP",         "stop",                  COLOUR_AMBER,  false, -1},
    {{216, 28, 96, 28},  "OFF",          "off",                   COLOUR_RED,    false, -1},
    {{8, 59, 96, 38},    "CLEAR\nFAULT", "clear fault",           COLOUR_COLD,   false, -1},
    {{112, 59, 96, 38},  "REBOOT",       "reboot",                COLOUR_DIM,    true,  -1},
    {{216, 59, 96, 38},  "SHUT\nDOWN",   "shutdown",              COLOUR_DIM,    true,  -1},
    {{252, 101, 62, 28}, "AUTO",         "set vout auto",         COLOUR_ACCENT, false, -1},
    {{252, 133, 62, 28}, "AUTO",         "set cooling fan auto",  COLOUR_ACCENT, false, -1},
    {{252, 165, 62, 28}, "AUTO",         "set cooling pump auto", COLOUR_ACCENT, false, -1},
};

/** A slider row: label, track, value and (in sButtons) its AUTO button. */
struct Slider {
    const char* label;
    int16_t     topPx;
    const char* setFormat;      // printf format of the command, takes the percent
    uint8_t   (*percentNow)();  // level in use, percent
    bool      (*manual)();      // true while a manual level is held
    TextCell    valueCell;
    int16_t     shownPercent;   // percent drawn; -1 = not drawn yet
};

static constexpr int16_t SLIDER_ROW_HEIGHT = 30;
static constexpr int16_t SLIDER_ZONE_X     = 50;    // touch area, redrawn as one
static constexpr int16_t SLIDER_ZONE_WIDTH = 140;
static constexpr int16_t SLIDER_TRACK_X    = 62;
static constexpr int16_t SLIDER_TRACK_WIDTH = 116;
static constexpr int16_t SLIDER_TRACK_HEIGHT = 8;
static constexpr int16_t SLIDER_KNOB_PX   = 9;      // knob radius
static constexpr uint8_t BUTTON_RADIUS_PX = 6;
static constexpr uint8_t DRIVE_SLIDER     = 0;

static uint8_t drivePercent() {
    const float fraction =
        amplifier::hasVoutOverride() ? amplifier::getVoutOverride() : driveFraction();
    return static_cast<uint8_t>(lroundf(clampTo(fraction, 0.0f, 1.0f) * 100.0f));
}

static uint8_t fanPercent() {
    static constexpr float FAN_FULL_DUTY = 255.0f;
    return static_cast<uint8_t>(lroundf(cooling::getFanSpeed() * 100.0f / FAN_FULL_DUTY));
}

static bool fanManual()  { return !cooling::isFanAuto(); }
static bool pumpManual() { return !cooling::isPumpAuto(); }

static constexpr uint8_t SLIDER_COUNT = 3;
static Slider sSliders[SLIDER_COUNT] = {
    {"DRIVE", 100, "set vout %u%%",         drivePercent,          amplifier::hasVoutOverride,
     {{192, 107, 54, 16}, nullptr, 2, Align::Right}, -1},
    {"FAN",   132, "set cooling fan %u%%",  fanPercent,            fanManual,
     {{192, 139, 54, 16}, nullptr, 2, Align::Right}, -1},
    {"PUMP",  164, "set cooling pump %u%%", cooling::getPumpSpeed, pumpManual,
     {{192, 171, 54, 16}, nullptr, 2, Align::Right}, -1},
};

static TextCell sDriveVoltsCell  = {{6, 116, 42, 8}, nullptr, 1, Align::Left};
static TextCell sControlNoteCell = {{8, 195, 304, 10}, nullptr, 1, Align::Left};

static int8_t   sPressedButton  = -1;
static int8_t   sArmedButton    = -1;    // confirmed button waiting for its second tap
static uint32_t sArmedUntilMs   = 0;
static int8_t   sDraggedSlider  = -1;    // slider under the finger
static uint8_t  sSliderPending  = 0;     // value under the finger, percent
static char     sReply[CELL_TEXT_LENGTH] = "";
static uint32_t sReplyUntilMs   = 0;
static bool     sReplyShown     = false;

static Rect sliderZone(const Slider& slider) {
    return {SLIDER_ZONE_X, slider.topPx, SLIDER_ZONE_WIDTH, SLIDER_ROW_HEIGHT};
}

static void drawControlStatic() {
    // DRIVE has the volts figure under it; the others are centred on their track
    for (uint8_t sliderIndex = 0; sliderIndex < SLIDER_COUNT; ++sliderIndex) {
        const Slider& slider = sSliders[sliderIndex];
        const int16_t labelY = (sliderIndex == DRIVE_SLIDER)
                                   ? slider.topPx + 5
                                   : slider.topPx + (SLIDER_ROW_HEIGHT - GLYPH_HEIGHT) / 2;
        drawLabel(6, labelY, slider.label, COLOUR_DIM);
    }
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

/** Percent a slider shows: the finger while dragging, else the level in use. */
static uint8_t sliderValue(uint8_t sliderIndex) {
    if (sDraggedSlider == sliderIndex) { return sSliderPending; }
    return clampTo<uint8_t>(sSliders[sliderIndex].percentNow(), 0, 100);
}

static bool stepSlider(uint8_t sliderIndex) {
    Slider& slider = sSliders[sliderIndex];
    const uint8_t percent = sliderValue(sliderIndex);
    if (percent == slider.shownPercent) { return false; }
    const Rect    zone     = sliderZone(slider);
    const int16_t trackY   = slider.topPx + (SLIDER_ROW_HEIGHT - SLIDER_TRACK_HEIGHT) / 2;
    const int16_t filledPx = SLIDER_TRACK_WIDTH * percent / 100;
    const int16_t knobX    = SLIDER_TRACK_X + filledPx;
    const int16_t knobY    = trackY + SLIDER_TRACK_HEIGHT / 2;
    sPanel.fillRect(zone.xPx, zone.yPx, zone.widthPx, zone.heightPx, COLOUR_BACKGROUND);
    sPanel.fillRoundRect(SLIDER_TRACK_X, trackY, SLIDER_TRACK_WIDTH, SLIDER_TRACK_HEIGHT,
                         SLIDER_TRACK_HEIGHT / 2, COLOUR_PANEL);
    sPanel.fillRoundRect(SLIDER_TRACK_X, trackY, filledPx, SLIDER_TRACK_HEIGHT,
                         SLIDER_TRACK_HEIGHT / 2, COLOUR_ACCENT);
    sPanel.fillCircle(knobX, knobY, SLIDER_KNOB_PX, COLOUR_TEXT);
    sPanel.fillCircle(knobX, knobY, SLIDER_KNOB_PX - 4, COLOUR_ACCENT);
    slider.shownPercent = percent;
    return true;
}

/** The value is amber while dragging or while a manual level is held. */
static bool stepSliderValue(uint8_t sliderIndex) {
    Slider& slider = sSliders[sliderIndex];
    char text[CELL_TEXT_LENGTH];
    snprintf(text, sizeof(text), "%u%%", static_cast<unsigned>(sliderValue(sliderIndex)));
    const bool amber = (sDraggedSlider == sliderIndex) || slider.manual();
    return updateCell(slider.valueCell, text, amber ? COLOUR_AMBER : COLOUR_TEXT);
}

static bool stepDriveVolts(uint8_t /*unused*/) {
    char text[CELL_TEXT_LENGTH];
    snprintf(text, sizeof(text), "%.0f V",
             static_cast<double>(AMPLIFIER_MAX_VOLTAGE_VAC * sliderValue(DRIVE_SLIDER) / 100.0f));
    return updateCell(sDriveVoltsCell, text, COLOUR_DIM);
}

static bool stepControlNote(uint8_t /*unused*/) {
    if (sArmedButton >= 0) {
        return updateCell(sControlNoteCell, "Tap the button again to confirm", COLOUR_AMBER);
    }
    if (sReplyShown) { return updateCell(sControlNoteCell, sReply, COLOUR_TEXT); }
    char text[CELL_TEXT_LENGTH] = "Manual:";
    bool anyManual = false;
    for (const Slider& slider : sSliders) {
        if (!slider.manual()) { continue; }
        strlcat(text, " ", sizeof(text));
        strlcat(text, slider.label, sizeof(text));
        anyManual = true;
    }
    if (anyManual) {
        strlcat(text, " (AUTO to release)", sizeof(text));
        return updateCell(sControlNoteCell, text, COLOUR_AMBER);
    }
    return updateCell(sControlNoteCell, "Drag a slider to set a level by hand", COLOUR_DIM);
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
    {stepButton, 4}, {stepButton, 5}, {stepButton, 6}, {stepButton, 7}, {stepButton, 8},
    {stepSlider, 0}, {stepSlider, 1}, {stepSlider, 2},
    {stepSliderValue, 0}, {stepSliderValue, 1}, {stepSliderValue, 2},
    {stepDriveVolts, 0}, {stepControlNote, 0},
};

static void expireControl(uint32_t nowMs) {
    if (sReplyShown && static_cast<int32_t>(nowMs - sReplyUntilMs) >= 0) { sReplyShown = false; }
    if (sArmedButton >= 0 && static_cast<int32_t>(nowMs - sArmedUntilMs) >= 0) { sArmedButton = -1; }
}

static void invalidateControl() {
    sDriveVoltsCell.drawn  = false;
    sControlNoteCell.drawn = false;
    for (Button& button : sButtons) { button.shownLook = -1; }
    for (Slider& slider : sSliders) {
        slider.valueCell.drawn = false;
        slider.shownPercent    = -1;
    }
}

/** @return true when the press landed on a button or the slider. */
static bool pressControl(Point position) {
    for (uint8_t buttonIndex = 0; buttonIndex < BUTTON_COUNT; ++buttonIndex) {
        if (sButtons[buttonIndex].box.contains(position)) { sPressedButton = buttonIndex; }
    }
    for (uint8_t sliderIndex = 0; sliderIndex < SLIDER_COUNT; ++sliderIndex) {
        if (!sliderZone(sSliders[sliderIndex]).contains(position)) { continue; }
        sDraggedSlider = sliderIndex;
        sSliderPending = display_ui::sliderPercent(position.xPx, SLIDER_TRACK_X,
                                                   SLIDER_TRACK_WIDTH);
    }
    return sPressedButton >= 0 || sDraggedSlider >= 0;
}

static void dragControl(Point position) {
    if (sDraggedSlider >= 0) {
        sSliderPending = display_ui::sliderPercent(position.xPx, SLIDER_TRACK_X,
                                                   SLIDER_TRACK_WIDTH);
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
    if (sDraggedSlider >= 0) {
        char line[32];
        snprintf(line, sizeof(line), sSliders[sDraggedSlider].setFormat,
                 static_cast<unsigned>(sSliderPending));
        runCommand(line);
        sDraggedSlider = -1;
    }
}

static void leaveControl() {
    sPressedButton  = -1;
    sArmedButton    = -1;
    sDraggedSlider  = -1;
}

/** Tab icon: three sliders. */
static void drawControlIcon(Point centre, uint16_t colour, uint16_t background) {
    static constexpr int16_t KNOB_OFFSETS[] = {-4, 5, -1};
    for (int16_t row = 0; row < 3; ++row) {
        const int16_t rowY  = centre.yPx + (row - 1) * 7;
        const int16_t knobX = centre.xPx + KNOB_OFFSETS[row];
        sPanel.fillRect(centre.xPx - 11, rowY - 1, 22, 2, colour);
        sPanel.fillCircle(knobX, rowY, 3, colour);
        sPanel.fillCircle(knobX, rowY, 1, background);
    }
}

const PageDef CONTROL_PAGE = {
    drawControlIcon, nullptr, nullptr, expireControl, invalidateControl, drawControlStatic,
    CONTROL_STEPS, countOf(CONTROL_STEPS), pressControl, dragControl, releaseControl, leaveControl,
};

} // namespace display
