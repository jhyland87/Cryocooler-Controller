/**
 * @file logger.cpp
 * @brief In-RAM ring buffer log implementation.
 */

#include "logger.h"

#ifdef ARDUINO
#  include <Arduino.h>   // millis(), Serial
#  include <time.h>      // time()
#else
#  include <cstring>
#  include <cstdint>
#  include <ctime>
// millis() stub provided by test/test_native/stubs/arduino_stub.cpp
extern "C" uint32_t millis();
#endif

// ── Ring buffer state ─────────────────────────────────────────────────────────

namespace logger {

static_assert((CAPACITY & (CAPACITY - 1u)) == 0,
              "CAPACITY must be a power of two for efficient modulo");

static Entry   buf_[CAPACITY];
static uint8_t head_  = 0;   ///< Index of the next write slot
static uint8_t count_ = 0;   ///< Number of valid entries (≤ CAPACITY)

static uint32_t lastSequence_ = 0;   ///< Sequence number of the newest line; survives clear()
static uint16_t lastCommand_  = 0;   ///< Number given to the latest command
static uint8_t  commandDepth_ = 0;   ///< Open CommandScope objects
#ifdef ARDUINO
static TaskHandle_t commandTask_ = nullptr;   ///< Task running the command
#endif

// ── CommandScope ──────────────────────────────────────────────────────────────

CommandScope::CommandScope() {
    if (commandDepth_++ > 0) { return; }
    // 0 means "no command", so the number skips it when it wraps.
    if (++lastCommand_ == 0) { lastCommand_ = 1; }
#ifdef ARDUINO
    commandTask_ = xTaskGetCurrentTaskHandle();
#endif
}

CommandScope::~CommandScope() {
    --commandDepth_;
}

/** Command number for a line pushed now; 0 outside a command or on another task. */
static uint16_t activeCommand() {
    if (commandDepth_ == 0) { return 0; }
#ifdef ARDUINO
    if (xTaskGetCurrentTaskHandle() != commandTask_) { return 0; }
#endif
    return lastCommand_;
}

// ── push ─────────────────────────────────────────────────────────────────────

void push(const char* text) {
    push(text, strlen(text));
}

void push(const char* text, size_t len, bool truncated) {
    Entry& entry    = buf_[head_];
    entry.ms        = millis();
    entry.epoch     = static_cast<int64_t>(time(nullptr));
    entry.command   = activeCommand();
    entry.sequence  = ++lastSequence_;
    entry.truncated = truncated || len > static_cast<size_t>(MAX_MSG_LEN - 1);

    const size_t copy_len = (len < static_cast<size_t>(MAX_MSG_LEN - 1))
                            ? len
                            : static_cast<size_t>(MAX_MSG_LEN - 1);
    memcpy(entry.text, text, copy_len);
    entry.text[copy_len] = '\0';

    head_  = static_cast<uint8_t>((head_ + 1u) & (CAPACITY - 1u));
    if (count_ < CAPACITY) { ++count_; }
}

// ── count / get / clear ───────────────────────────────────────────────────────

uint8_t count() { return count_; }

const Entry& get(uint8_t idx) {
    // idx 0 = oldest entry.
    // When the buffer is not yet full the oldest entry is at slot 0.
    // Once full the oldest entry is at head_ (the slot about to be overwritten).
    const uint8_t slot = (count_ < CAPACITY)
                         ? idx
                         : static_cast<uint8_t>((head_ + idx) & (CAPACITY - 1u));
    return buf_[slot];
}

void clear() {
    head_  = 0;
    count_ = 0;
}

int64_t getLastLogEpoch() {
    if (count_ == 0) return 0;
    return get(count_ - 1).epoch;
}

// ── fillJson ─────────────────────────────────────────────────────────────────

void fillJson(JsonArray arr, uint8_t maxEntries) {
    const uint8_t entryCount = count_;
    if (entryCount == 0) return;

    // Emit only the most-recent `total` entries.
    const uint8_t total = (maxEntries > 0 && entryCount > maxEntries) ? maxEntries : entryCount;
    const uint8_t start = entryCount - total;

    for (uint8_t entryIndex = start; entryIndex < entryCount; ++entryIndex) {
        const Entry& entry = get(entryIndex);
        JsonObject   obj   = arr.add<JsonObject>();
        obj["ms"]        = entry.ms;
        obj["epoch"]     = entry.epoch;
        obj["text"]      = entry.text;
        obj["seq"]       = entry.sequence;
        if (entry.command != 0) { obj["cmd"] = entry.command; }
        if (entry.truncated)    { obj["cut"] = true; }
    }
}

} // namespace logger

// ── LogStream ─────────────────────────────────────────────────────────────────

LogStream Log;

LogStream LogStream::createChildLogger(const char* name) const {
    return LogStream(name);
}

size_t LogStream::write(uint8_t character) {
#ifdef ARDUINO
    // Prefixed streams defer their Serial output to flushLine() so that the
    // "[name] " prefix can be prepended to the complete line in one write.
    // Un-prefixed streams mirror each byte immediately for minimal latency.
    if (prefix_ == nullptr) {
        Serial.write(character);
    }
#endif

    if (pos_ < static_cast<uint8_t>(sizeof(line_) - 1u)) {
        line_[pos_++] = static_cast<char>(character);
    } else if (character != '\n') {
        cut_ = true;
    }

    if (character == '\n') {
        flushLine();
    }

    return 1;
}

size_t LogStream::write(const uint8_t* buf, size_t size) {
    for (size_t byteIndex = 0; byteIndex < size; ++byteIndex) {
        write(buf[byteIndex]);
    }
    return size;
}

void LogStream::flushLine() {
    line_[pos_] = '\0';

    if (prefix_ != nullptr) {
        // Build the prefixed line once, then send it to both Serial and the
        // ring buffer.  snprintf truncates gracefully if the combined string
        // exceeds MAX_MSG_LEN.
        char prefixed[logger::MAX_MSG_LEN];
        const int written = snprintf(prefixed, sizeof(prefixed), "[%s] %s", prefix_, line_);
        const bool   fits = written > 0 && written < static_cast<int>(logger::MAX_MSG_LEN);
        const size_t len  = fits ? static_cast<size_t>(written)
                                 : static_cast<size_t>(logger::MAX_MSG_LEN - 1u);
#ifdef ARDUINO
        // prefixed already contains the trailing '\n' (stored in line_ before
        // flushLine() was called), so no extra write is needed.
        Serial.print(prefixed);
#endif
        logger::push(prefixed, len, cut_ || !fits);
    } else {
        logger::push(line_, pos_, cut_);
    }

    pos_ = 0;
    cut_ = false;
}
