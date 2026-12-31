/**
 * @file Arduino.h
 * @brief The parts of the Arduino core the display code and Adafruit GFX use, for the host preview.
 */

#ifndef PREVIEW_ARDUINO_H
#define PREVIEW_ARDUINO_H

#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#include "Print.h"

#ifndef PROGMEM
#define PROGMEM
#endif

#define DEG_TO_RAD 0.017453292519943295f
#define radians(degrees) ((degrees) * DEG_TO_RAD)
#define F(text) (reinterpret_cast<const __FlashStringHelper*>(text))

/** Just enough of Arduino's String for Adafruit GFX's getTextBounds(). */
class String : public std::string {
public:
    using std::string::string;
};

static constexpr uint8_t HIGH      = 1;
static constexpr uint8_t LOW       = 0;
static constexpr uint8_t OUTPUT    = 1;
static constexpr uint8_t MSBFIRST  = 1;
static constexpr uint8_t SPI_MODE0 = 0;

extern "C" uint32_t millis(void);
inline void pinMode(uint8_t /*pin*/, uint8_t /*mode*/) {}
inline void digitalWrite(uint8_t /*pin*/, uint8_t /*level*/) {}

/** The console: the preview prints nothing. */
class SerialStub : public Print {
public:
    size_t write(uint8_t /*character*/) override { return 1; }
};
extern SerialStub Serial;

class SPISettings {
public:
    SPISettings(uint32_t /*clock*/, uint8_t /*bitOrder*/, uint8_t /*dataMode*/) {}
};

/** Only the touch controller reads the bus: it answers as an untouched panel. */
class SPIClass {
public:
    void beginTransaction(const SPISettings& /*settings*/) {}
    void endTransaction() {}
    uint8_t transfer(uint8_t value) {
        lastControl_ = value;
        return 0;
    }
    uint16_t transfer16(uint16_t /*value*/) {
        // Z2 (control 0xC0) full scale and everything else 0 gives zero pressure
        return lastControl_ == 0xC0 ? 0x7FF8 : 0;
    }

private:
    uint8_t lastControl_ = 0;
};
extern SPIClass SPI;

#endif // PREVIEW_ARDUINO_H
