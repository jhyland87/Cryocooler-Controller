/**
 * @file display_ui.h
 * @brief Hardware-free helpers for the touch display: touch calibration, hit
 *        tests, the slider value and the chart history and scaling.
 */

#ifndef DISPLAY_UI_H
#define DISPLAY_UI_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

namespace display_ui {

/** A position in screen pixels, or a raw touch reading. */
struct Point {
    int16_t xPx;
    int16_t yPx;
};

/** A rectangle in screen pixels. */
struct Rect {
    int16_t xPx;
    int16_t yPx;
    int16_t widthPx;
    int16_t heightPx;

    /** @return true if @p point is inside the rectangle. */
    constexpr bool contains(Point point) const {
        return point.xPx >= xPx && point.xPx < xPx + widthPx &&
               point.yPx >= yPx && point.yPx < yPx + heightPx;
    }
};

/**
 * @brief Maps raw touch readings to screen pixels.
 *
 * A full affine map, so it covers any axis swap, mirror or offset of the
 * touch panel against the display.
 */
struct TouchCalibration {
    float xFromRawX;
    float xFromRawY;
    float xOffsetPx;
    float yFromRawX;
    float yFromRawY;
    float yOffsetPx;

    /**
     * @param rawX, rawY Touch controller readings.
     * @return The screen position, not clamped to the screen.
     */
    Point toScreen(int16_t rawX, int16_t rawY) const {
        const float xPx = xFromRawX * rawX + xFromRawY * rawY + xOffsetPx;
        const float yPx = yFromRawX * rawX + yFromRawY * rawY + yOffsetPx;
        return {static_cast<int16_t>(lroundf(xPx)), static_cast<int16_t>(lroundf(yPx))};
    }
};

/**
 * Work out the calibration from three taps on known screen positions.
 * @param raw     Touch reading of each tap.
 * @param screen  Where each target was drawn.
 * @param result  Receives the calibration.
 * @return false if the raw points are on one line (or repeated), so no map exists.
 */
inline bool solveTouchCalibration(const Point raw[3], const Point screen[3],
                                  TouchCalibration& result) {
    const float rawX0 = raw[0].xPx, rawY0 = raw[0].yPx;
    const float rawX1 = raw[1].xPx, rawY1 = raw[1].yPx;
    const float rawX2 = raw[2].xPx, rawY2 = raw[2].yPx;
    const float determinant =
        rawX0 * (rawY1 - rawY2) - rawY0 * (rawX1 - rawX2) + (rawX1 * rawY2 - rawX2 * rawY1);
    // twice the triangle area in raw counts; a real calibration is in the millions
    static constexpr float MIN_DETERMINANT = 1e4f;
    if (fabsf(determinant) < MIN_DETERMINANT) { return false; }

    // Cramer's rule, once for the screen X row and once for the screen Y row
    const auto solveRow = [&](float out0, float out1, float out2,
                              float& fromRawX, float& fromRawY, float& offset) {
        fromRawX = (out0 * (rawY1 - rawY2) - rawY0 * (out1 - out2) +
                    (out1 * rawY2 - out2 * rawY1)) / determinant;
        fromRawY = (rawX0 * (out1 - out2) - out0 * (rawX1 - rawX2) +
                    (rawX1 * out2 - rawX2 * out1)) / determinant;
        offset   = (rawX0 * (rawY1 * out2 - rawY2 * out1) -
                    rawY0 * (rawX1 * out2 - rawX2 * out1) +
                    out0 * (rawX1 * rawY2 - rawX2 * rawY1)) / determinant;
    };
    solveRow(screen[0].xPx, screen[1].xPx, screen[2].xPx,
             result.xFromRawX, result.xFromRawY, result.xOffsetPx);
    solveRow(screen[0].yPx, screen[1].yPx, screen[2].yPx,
             result.yFromRawX, result.yFromRawY, result.yOffsetPx);
    return true;
}

/**
 * Slider value for a touch position.
 * @param touchXPx      Touch X position.
 * @param trackXPx      Left end of the slider track (0 %).
 * @param trackWidthPx  Track length (the right end is 100 %).
 * @return 0 to 100; positions past either end are clamped.
 */
inline uint8_t sliderPercent(int16_t touchXPx, int16_t trackXPx, int16_t trackWidthPx) {
    if (trackWidthPx <= 0 || touchXPx <= trackXPx) { return 0; }
    if (touchXPx >= trackXPx + trackWidthPx) { return 100; }
    const int32_t offsetPx = touchXPx - trackXPx;
    return static_cast<uint8_t>((offsetPx * 100 + trackWidthPx / 2) / trackWidthPx);
}

/**
 * Rows a line takes when wrapped.
 * @param length   Characters in the line.
 * @param columns  Characters that fit on a row.
 * @return At least 1, so an empty line still takes a row; 0 if @p columns is 0.
 */
inline uint8_t wrappedRowCount(size_t length, uint8_t columns) {
    if (columns == 0) { return 0; }
    if (length == 0) { return 1; }
    return static_cast<uint8_t>((length + columns - 1) / columns);
}

/** @brief Counts quick taps in a row, for a hidden gesture. */
struct TapCounter {
    uint8_t  count      = 0;
    uint32_t firstTapMs = 0;

    /** Forgets the taps counted so far. */
    void reset() { count = 0; }

    /**
     * Counts one tap.
     * @param nowMs     Time of the tap.
     * @param required  Taps that complete the gesture.
     * @param windowMs  Time allowed from the first tap to the last.
     * @return true on the tap that completes the gesture; the count then starts over.
     */
    bool tap(uint32_t nowMs, uint8_t required, uint32_t windowMs) {
        if (count == 0 || static_cast<uint32_t>(nowMs - firstTapMs) > windowMs) {
            count      = 0;
            firstTapMs = nowMs;
        }
        if (++count < required) { return false; }
        count = 0;
        return true;
    }
};

/**
 * @brief Fixed-size history for a chart; the oldest sample drops off when full.
 *
 * A NaN sample marks a missing reading and is drawn as a gap.
 */
template <size_t CAPACITY>
class SampleRing {
public:
    /** @param value New sample (NaN for a missing reading). */
    void push(float value) {
        samples_[(first_ + count_) % CAPACITY] = value;
        if (count_ < CAPACITY) {
            ++count_;
        } else {
            first_ = (first_ + 1) % CAPACITY;
        }
    }

    /** @return Number of samples held. */
    size_t size() const { return count_; }

    /** @return Sample @p index, where 0 is the oldest. */
    float at(size_t index) const { return samples_[(first_ + index) % CAPACITY]; }

    /**
     * Lowest and highest sample, skipping NaN.
     * @return false if there is no valid sample.
     */
    bool range(float& lowest, float& highest) const {
        bool found = false;
        for (size_t index = 0; index < count_; ++index) {
            const float value = at(index);
            if (isnan(value)) { continue; }
            if (!found || value < lowest) { lowest = value; }
            if (!found || value > highest) { highest = value; }
            found = true;
        }
        return found;
    }

private:
    float  samples_[CAPACITY] = {};
    size_t first_ = 0;
    size_t count_ = 0;
};

/**
 * Widen a chart range so it is at least @p minSpan tall, keeping its centre.
 * @param lowest, highest  Range to widen in place.
 * @param minSpan          Smallest allowed height of the range.
 */
inline void widenRange(float& lowest, float& highest, float minSpan) {
    if (highest - lowest >= minSpan) { return; }
    const float centre = (highest + lowest) / 2.0f;
    lowest  = centre - minSpan / 2.0f;
    highest = centre + minSpan / 2.0f;
}

/**
 * Height of @p value above the bottom of a chart.
 * @param value            Sample to place.
 * @param lowest, highest  Chart range (highest > lowest).
 * @param heightPx         Chart height.
 * @return 0 (bottom row) to heightPx - 1 (top row), clamped.
 */
inline int16_t chartRowAbove(float value, float lowest, float highest, int16_t heightPx) {
    const float fraction = (value - lowest) / (highest - lowest);
    const float rowAbove = fraction * static_cast<float>(heightPx - 1);
    if (rowAbove <= 0.0f) { return 0; }
    if (rowAbove >= static_cast<float>(heightPx - 1)) { return heightPx - 1; }
    return static_cast<int16_t>(lroundf(rowAbove));
}

} // namespace display_ui

#endif // DISPLAY_UI_H
