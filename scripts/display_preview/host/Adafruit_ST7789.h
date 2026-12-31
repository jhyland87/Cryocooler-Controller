/**
 * @file Adafruit_ST7789.h
 * @brief Stand-in for the panel: the real Adafruit_GFX drawing into an RGB565 framebuffer.
 *
 * Lines and rectangles follow Adafruit_SPITFT, which draws nothing for a zero
 * size and flips a negative one.
 */

#ifndef PREVIEW_ADAFRUIT_ST7789_H
#define PREVIEW_ADAFRUIT_ST7789_H

#include <Adafruit_GFX.h>

#include "Arduino.h"

class Adafruit_ST7789 : public Adafruit_GFX {
public:
    static constexpr int16_t LONG_SIDE_PX  = 320;
    static constexpr int16_t SHORT_SIDE_PX = 240;

    Adafruit_ST7789(SPIClass* /*bus*/, int8_t /*chipSelect*/, int8_t /*dataCommand*/,
                    int8_t /*reset*/)
        : Adafruit_GFX(SHORT_SIDE_PX, LONG_SIDE_PX) {}

    void init(uint16_t /*width*/, uint16_t /*height*/) {}
    void sendCommand(uint8_t /*command*/, const uint8_t* /*data*/, uint8_t /*length*/) {}

    void drawPixel(int16_t xPx, int16_t yPx, uint16_t colour) override {
        if (xPx < 0 || yPx < 0 || xPx >= width() || yPx >= height()) { return; }
        pixels_[yPx * width() + xPx] = colour;
    }

    void fillRect(int16_t xPx, int16_t yPx, int16_t widthPx, int16_t heightPx,
                  uint16_t colour) override {
        if (widthPx == 0 || heightPx == 0) { return; }
        if (widthPx < 0) { xPx += widthPx + 1; widthPx = -widthPx; }
        if (heightPx < 0) { yPx += heightPx + 1; heightPx = -heightPx; }
        for (int16_t row = yPx; row < yPx + heightPx; ++row) {
            for (int16_t column = xPx; column < xPx + widthPx; ++column) {
                drawPixel(column, row, colour);
            }
        }
    }
    void writeFillRect(int16_t xPx, int16_t yPx, int16_t widthPx, int16_t heightPx,
                       uint16_t colour) override {
        fillRect(xPx, yPx, widthPx, heightPx, colour);
    }
    void drawFastHLine(int16_t xPx, int16_t yPx, int16_t widthPx, uint16_t colour) override {
        fillRect(xPx, yPx, widthPx, 1, colour);
    }
    void drawFastVLine(int16_t xPx, int16_t yPx, int16_t heightPx, uint16_t colour) override {
        fillRect(xPx, yPx, 1, heightPx, colour);
    }
    void writeFastHLine(int16_t xPx, int16_t yPx, int16_t widthPx, uint16_t colour) override {
        fillRect(xPx, yPx, widthPx, 1, colour);
    }
    void writeFastVLine(int16_t xPx, int16_t yPx, int16_t heightPx, uint16_t colour) override {
        fillRect(xPx, yPx, 1, heightPx, colour);
    }

    void setAddrWindow(uint16_t xPx, uint16_t yPx, uint16_t widthPx, uint16_t heightPx) {
        if (xPx + widthPx > width() || yPx + heightPx > height()) {
            fprintf(stderr, "address window off screen: %u,%u %u x %u\n", xPx, yPx, widthPx,
                    heightPx);
        }
        window_ = {xPx, yPx, widthPx, heightPx};
        windowOffset_ = 0;
    }
    void writePixels(uint16_t* colours, uint32_t count) {
        for (uint32_t pixelIndex = 0; pixelIndex < count; ++pixelIndex, ++windowOffset_) {
            drawPixel(window_.xPx + windowOffset_ % window_.widthPx,
                      window_.yPx + windowOffset_ / window_.widthPx, colours[pixelIndex]);
        }
    }

    /** @return The screen, row by row in the current rotation. */
    const uint16_t* pixels() const { return pixels_; }

private:
    struct Window {
        uint16_t xPx, yPx, widthPx, heightPx;
    };
    uint16_t pixels_[static_cast<size_t>(LONG_SIDE_PX) * SHORT_SIDE_PX] = {};
    Window   window_       = {0, 0, 1, 1};
    uint32_t windowOffset_ = 0;
};

#endif // PREVIEW_ADAFRUIT_ST7789_H
