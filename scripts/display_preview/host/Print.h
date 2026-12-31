/**
 * @file Print.h
 * @brief Host version of Arduino's Print, as far as the preview needs it.
 */

#ifndef PREVIEW_PRINT_H
#define PREVIEW_PRINT_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

class __FlashStringHelper;

class Print {
public:
    virtual ~Print() = default;
    virtual size_t write(uint8_t character) = 0;
    virtual size_t write(const uint8_t* buffer, size_t length) {
        for (size_t byteIndex = 0; byteIndex < length; ++byteIndex) { write(buffer[byteIndex]); }
        return length;
    }

    size_t print(const char* text) {
        return write(reinterpret_cast<const uint8_t*>(text), strlen(text));
    }
    size_t print(const __FlashStringHelper* text) {
        return print(reinterpret_cast<const char*>(text));
    }
    size_t println(const char* text = "") {
        const size_t written = print(text);
        return written + print("\n");
    }
    size_t println(const __FlashStringHelper* text) {
        return println(reinterpret_cast<const char*>(text));
    }
    int printf(const char* format, ...) {
        char text[256];
        va_list arguments;
        va_start(arguments, format);
        const int length = vsnprintf(text, sizeof(text), format, arguments);
        va_end(arguments);
        print(text);
        return length;
    }
};

#endif // PREVIEW_PRINT_H
