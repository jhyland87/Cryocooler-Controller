/**
 * @file windowed_rms.h
 * @brief RMS of a sample stream over back-to-back windows of a fixed length.
 *
 * Header-only and free of Arduino calls, so the same logic runs on the ESP32
 * and in the native unit tests.
 */

#pragma once

#include <math.h>
#include <stdint.h>

class WindowedRms {
public:
    /** @param windowSamples Samples per window; at least 1. */
    explicit WindowedRms(uint16_t windowSamples)
        : windowSamples_(windowSamples < 1 ? 1 : windowSamples) {}

    /**
     * Feed one sample.
     * @param sample The sample.
     * @return true when this sample completed a window and value() changed.
     */
    bool add(float sample) {
        sumSquares_ += sample * sample;
        if (++count_ < windowSamples_) {
            return false;
        }
        rms_        = sqrtf(sumSquares_ / static_cast<float>(count_));
        sumSquares_ = 0.0f;
        count_      = 0;
        return true;
    }

    /** Drop the part-filled window and the last result. */
    void reset() {
        sumSquares_ = 0.0f;
        count_      = 0;
        rms_        = NAN;
    }

    /** @return RMS of the last full window; NaN until one has completed. */
    float value() const { return rms_; }

private:
    uint16_t windowSamples_;
    float    sumSquares_ = 0.0f;
    uint16_t count_      = 0;
    float    rms_        = NAN;
};
