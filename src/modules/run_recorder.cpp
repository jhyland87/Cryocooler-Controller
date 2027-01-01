/**
 * @file run_recorder.cpp
 * @brief PSRAM run recorder and the GET /api/history endpoint.
 *
 * reserveStorage() takes the buffer first thing in setup(), so it lands at the
 * same PSRAM address every boot; init() then keeps the samples a soft reboot
 * (OTA, 'reboot', a crash) left there. A power cycle starts empty.
 *
 * service() runs on loop() (Core 1) and pushes one sample a second. The HTTP
 * filler runs in the async TCP task and reads samples by sequence number. A
 * spinlock guards each push and copy; a sample overwritten while a response is
 * streaming is skipped. No ISR touches the PSRAM buffer.
 */

#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <pb_encode.h>
#include <algorithm>
#include <cstring>
#include <memory>

#include "run_recorder.h"
#include "web_auth.h"
#include "config.h"
#include "logger.h"
#include "run_history_ring.h"
#include "telemetry_pb.h"
#include "tick.h"

static LogStream _Log = Log.createChildLogger("run_recorder");

namespace run_recorder {

// ─── Channel table ────────────────────────────────────────────────────────────
// Keys match the dashboard's HISTORY_KEYS; the dashboard maps values by key.

using FrameReader = float (*)(const cryocooler_TelemetryFrame& frame);

struct Channel {
    const char* key;
    FrameReader read;
};

static const Channel CHANNELS[] = {
    {"cold_head.temp_c",           [](const cryocooler_TelemetryFrame& frame) { return frame.cold_head.temp_c; }},
    {"cold_head.ambient_temp_c",   [](const cryocooler_TelemetryFrame& frame) { return frame.cold_head.ambient_temp_c; }},
    {"cold_head.target_temp_c",    [](const cryocooler_TelemetryFrame& frame) { return frame.cold_head.target_temp_c; }},
    {"cold_head.voltage_v",        [](const cryocooler_TelemetryFrame& frame) { return frame.cold_head.voltage_v; }},
    {"cold_head.current_a",        [](const cryocooler_TelemetryFrame& frame) { return frame.cold_head.current_a; }},
    {"amplifier.power_w",          [](const cryocooler_TelemetryFrame& frame) { return frame.amplifier.power_w; }},
    {"system.voltage_v",           [](const cryocooler_TelemetryFrame& frame) { return frame.system.voltage_v; }},
    {"system.current_a",           [](const cryocooler_TelemetryFrame& frame) { return frame.system.current_a; }},
    {"cooling.fan_speed",          [](const cryocooler_TelemetryFrame& frame) { return frame.cooling.fan_speed; }},
    {"cooling.temp_c",             [](const cryocooler_TelemetryFrame& frame) { return frame.cooling.temp_c; }},
    {"cooling.flow_rate_lpm",      [](const cryocooler_TelemetryFrame& frame) { return frame.cooling.flow_rate_lpm; }},
    {"imu.accel_mag",              [](const cryocooler_TelemetryFrame& frame) { return frame.imu.accel_mag; }},
    {"imu.freq_hz",                [](const cryocooler_TelemetryFrame& frame) { return frame.imu.freq_hz; }},
    {"system.cpu_usage_percent",   [](const cryocooler_TelemetryFrame& frame) { return frame.system.cpu_usage_percent; }},
    {"system.heap_usage_percent",  [](const cryocooler_TelemetryFrame& frame) { return frame.system.heap_usage_percent; }},
    {"system.psram_usage_percent", [](const cryocooler_TelemetryFrame& frame) { return frame.system.psram_usage_percent; }},
    {"cold_head.cooling_rate",          [](const cryocooler_TelemetryFrame& frame) { return frame.cold_head.cooling_rate; }},
    {"cold_head.cooldown_pct",          [](const cryocooler_TelemetryFrame& frame) { return frame.cold_head.cooldown_pct; }},
    {"cold_head.delta_below_ambient_c", [](const cryocooler_TelemetryFrame& frame) { return frame.cold_head.delta_below_ambient_c; }},
    {"amplifier.voltage_v",             [](const cryocooler_TelemetryFrame& frame) { return frame.amplifier.voltage_v; }},
    {"amplifier.current_a",             [](const cryocooler_TelemetryFrame& frame) { return frame.amplifier.current_a; }},
    {"system.power_w",                  [](const cryocooler_TelemetryFrame& frame) { return frame.system.power_w; }},
    {"imu.roll_deg",                    [](const cryocooler_TelemetryFrame& frame) { return frame.imu.roll_deg; }},
    {"imu.pitch_deg",                   [](const cryocooler_TelemetryFrame& frame) { return frame.imu.pitch_deg; }},
    {"imu.yaw_deg",                     [](const cryocooler_TelemetryFrame& frame) { return frame.imu.yaw_deg; }},
    {"imu.temp_c",                      [](const cryocooler_TelemetryFrame& frame) { return frame.imu.temp_c; }},
    {"cooling.fan_rpm",                 [](const cryocooler_TelemetryFrame& frame) { return static_cast<float>(frame.cooling.fan_rpm); }},
    {"cooling.pump_speed",              [](const cryocooler_TelemetryFrame& frame) { return frame.cooling.pump_speed; }},
    {"cooling.pump_rpm",                [](const cryocooler_TelemetryFrame& frame) { return static_cast<float>(frame.cooling.pump_rpm); }},
    // No reading while WiFi is down, so the chart shows a gap.
    {"network.rssi_dbm",                [](const cryocooler_TelemetryFrame& frame) {
        return frame.network.connected ? static_cast<float>(frame.network.rssi_dbm) : NAN;
    }},
    {"amplifier.active_power_w",        [](const cryocooler_TelemetryFrame& frame) { return frame.amplifier.active_power_w; }},
    {"amplifier.power_factor",          [](const cryocooler_TelemetryFrame& frame) { return frame.amplifier.power_factor; }},
    {"amplifier.back_emf_v",            [](const cryocooler_TelemetryFrame& frame) { return frame.amplifier.back_emf_v; }},
    {"imu.vib_x_rms",                   [](const cryocooler_TelemetryFrame& frame) { return frame.imu.vib_x_rms; }},
    {"imu.vib_y_rms",                   [](const cryocooler_TelemetryFrame& frame) { return frame.imu.vib_y_rms; }},
    {"imu.vib_z_rms",                   [](const cryocooler_TelemetryFrame& frame) { return frame.imu.vib_z_rms; }},
};

static_assert(sizeof(CHANNELS) / sizeof(CHANNELS[0]) == run_history::CHANNEL_COUNT,
              "CHANNELS must have run_history::CHANNEL_COUNT entries");
static_assert(run_history::CHANNEL_COUNT <= sizeof(cryocooler_HistorySample{}.values) / sizeof(float),
              "raise HistorySample.values max_count in telemetry.options");
static_assert(run_history::CHANNEL_COUNT <= sizeof(cryocooler_RunHistoryHeader{}.channels)
                                            / sizeof(cryocooler_RunHistoryHeader{}.channels[0]),
              "raise RunHistoryHeader.channels max_count in telemetry.options");

// ─── State ────────────────────────────────────────────────────────────────────

// Marks the PSRAM block as holding samples in this firmware's layout.
struct StorageHeader {
    uint32_t magic;
    uint32_t layout;   ///< layoutHash(): capacity, sample size and the channel keys
};
static constexpr uint32_t STORAGE_MAGIC = 0x52484953;  // "RHIS"

/// Recorder time must stay well inside uint32 after a restore.
static constexpr uint32_t MAX_RESTORED_TIME_MS = 0x7FFFFFFF;

static StorageHeader*             sStorageHeader = nullptr;
static uint32_t                   sTimeBaseMs    = 0;   ///< added to uptime for every sample
static run_history::Ring          sRing;
static portMUX_TYPE               sRingLock      = portMUX_INITIALIZER_UNLOCKED;
static uint32_t                   sBootId        = 0;
static uint32_t                   sLastSampleMs  = 0;
static bool                       sHasSampled    = false;
static cryocooler_TelemetryFrame  sFrame;   // fillFrame() scratch, loop() only

// ─── Storage ──────────────────────────────────────────────────────────────────

static constexpr size_t SAMPLE_BYTES =
    static_cast<size_t>(RUN_RECORDER_CAPACITY) * sizeof(run_history::Sample);

/** FNV-1a over what a kept buffer must share with this firmware to be readable. */
static uint32_t layoutHash() {
    uint32_t hash = 2166136261u;
    const auto add = [&hash](const void* data, size_t length) {
        const auto* bytes = static_cast<const uint8_t*>(data);
        for (size_t index = 0; index < length; ++index) {
            hash = (hash ^ bytes[index]) * 16777619u;
        }
    };
    const uint32_t capacity   = RUN_RECORDER_CAPACITY;
    const uint32_t sampleSize = sizeof(run_history::Sample);
    const uint32_t periodMs   = RUN_RECORDER_PERIOD_MS;
    add(&capacity, sizeof(capacity));
    add(&sampleSize, sizeof(sampleSize));
    add(&periodMs, sizeof(periodMs));
    for (const Channel& channel : CHANNELS) {
        add(channel.key, strlen(channel.key) + 1);
    }
    return hash;
}

/** @return true if PSRAM kept its contents through the last reset. */
static bool resetKeepsPsram() {
    switch (esp_reset_reason()) {
        case ESP_RST_SW:
        case ESP_RST_PANIC:
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:
            return true;
        default:
            return false;  // power-on, brownout, EN pin: contents unknown
    }
}

static run_history::Sample* sampleStorage() {
    return reinterpret_cast<run_history::Sample*>(sStorageHeader + 1);
}

void reserveStorage() {
    if (sStorageHeader != nullptr) return;
    sStorageHeader = static_cast<StorageHeader*>(
        heap_caps_malloc(sizeof(StorageHeader) + SAMPLE_BYTES, MALLOC_CAP_SPIRAM));
}

/**
 * Adopt the samples a soft reboot left in the buffer and continue their time
 * base one period after the newest.
 * @return Samples kept; 0 if the buffer can't be trusted.
 */
static uint32_t restoreSamples() {
    if (!resetKeepsPsram()) return 0;
    if (sStorageHeader->magic != STORAGE_MAGIC || sStorageHeader->layout != layoutHash()) return 0;

    const uint32_t kept = sRing.restore(sampleStorage(), RUN_RECORDER_CAPACITY);
    run_history::Sample newest{};
    if (kept == 0 || !sRing.copyAt(sRing.endSeq() - 1, newest)) return 0;
    if (newest.uptimeMs > MAX_RESTORED_TIME_MS) return 0;

    sTimeBaseMs = newest.uptimeMs + RUN_RECORDER_PERIOD_MS;
    return kept;
}

// ─── Lifecycle ────────────────────────────────────────────────────────────────

module::InitStatus init() {
    if (Module::isInitialized()) return module::MODULE_INIT_SUCCESS;  // keep the recording

    reserveStorage();
    if (sStorageHeader == nullptr) {
        _Log.printf("PSRAM allocation of %u bytes failed, recorder off\n",
                    static_cast<unsigned>(sizeof(StorageHeader) + SAMPLE_BYTES));
        return module::MODULE_INIT_HARDWARE_ERROR;
    }

    const uint32_t kept = restoreSamples();
    if (kept == 0) {
        // Start empty. Clear the block so a later restore can't pick up old samples.
        sStorageHeader->magic = 0;
        memset(sampleStorage(), 0, SAMPLE_BYTES);
        sRing.attach(sampleStorage(), RUN_RECORDER_CAPACITY);
        sTimeBaseMs            = 0;
        sStorageHeader->layout = layoutHash();
        sStorageHeader->magic  = STORAGE_MAGIC;
    }

    sBootId = esp_random();
    _Log.printf("Recording %u samples every %u ms in %u KB of PSRAM at %p\n",
                static_cast<unsigned>(RUN_RECORDER_CAPACITY),
                static_cast<unsigned>(RUN_RECORDER_PERIOD_MS),
                static_cast<unsigned>(SAMPLE_BYTES / 1024u),
                static_cast<void*>(sStorageHeader));
    if (kept > 0) {
        _Log.printf("Kept %u samples from before the reboot\n", static_cast<unsigned>(kept));
    } else {
        _Log.println(F("History starts empty"));
    }
    return module::MODULE_INIT_SUCCESS;
}

module::ServiceStatus service() {
    if (!Module::isInitialized()) return module::MODULE_SERVICE_SKIPPED;

    const uint32_t nowMs = tick::nowMs();
    if (sHasSampled && nowMs - sLastSampleMs < RUN_RECORDER_PERIOD_MS) {
        return module::MODULE_SERVICE_SKIPPED;
    }
    sLastSampleMs = nowMs;
    sHasSampled   = true;

    telemetry::fillFrame(sFrame);
    float values[run_history::CHANNEL_COUNT];
    for (size_t index = 0; index < run_history::CHANNEL_COUNT; ++index) {
        values[index] = CHANNELS[index].read(sFrame);
    }
    const auto stateId = static_cast<int8_t>(sFrame.state.id);

    portENTER_CRITICAL(&sRingLock);
    sRing.push(nowMs + sTimeBaseMs, stateId, values);
    portEXIT_CRITICAL(&sRingLock);
    return module::MODULE_SERVICE_OK;
}

// ─── /api/history streaming ───────────────────────────────────────────────────

/// Per-request cursor. Encodes one message at a time and hands it out in chunks.
class HistoryStream {
public:
    explicit HistoryStream(uint32_t fromSeq) {
        portENTER_CRITICAL(&sRingLock);
        const uint32_t oldestSeq = sRing.oldestSeq();
        endSeq_ = sRing.endSeq();
        portEXIT_CRITICAL(&sRingLock);
        nextSeq_ = fromSeq < oldestSeq ? oldestSeq : fromSeq;
        if (nextSeq_ > endSeq_) nextSeq_ = endSeq_;
        encodeHeader();
    }

    /// AwsResponseFiller body: returns bytes written, 0 when done.
    size_t fill(uint8_t* buffer, size_t maxLen) {
        size_t written = 0;
        while (written < maxLen) {
            if (pendingPos_ == pendingLen_ && !encodeNextSample()) break;
            const size_t chunk = std::min(pendingLen_ - pendingPos_, maxLen - written);
            memcpy(buffer + written, pending_ + pendingPos_, chunk);
            pendingPos_ += chunk;
            written     += chunk;
        }
        return written;
    }

private:
    void encodeHeader() {
        cryocooler_RunHistoryHeader header = cryocooler_RunHistoryHeader_init_zero;
        header.boot_id        = sBootId;
        header.first_seq      = nextSeq_;
        header.end_seq        = endSeq_;
        header.uptime_base_ms = sTimeBaseMs;
        header.channels_count = run_history::CHANNEL_COUNT;
        for (size_t index = 0; index < run_history::CHANNEL_COUNT; ++index) {
            strlcpy(header.channels[index], CHANNELS[index].key, sizeof(header.channels[index]));
        }
        encode(cryocooler_RunHistoryHeader_fields, &header);
    }

    /// Encode the next sample still in the ring. Returns false when none are left.
    bool encodeNextSample() {
        run_history::Sample sample{};
        while (nextSeq_ < endSeq_) {
            portENTER_CRITICAL(&sRingLock);
            const bool     found  = sRing.copyAt(nextSeq_, sample);
            const uint32_t oldest = sRing.oldestSeq();
            portEXIT_CRITICAL(&sRingLock);
            if (found) break;
            // Overwritten while streaming: jump to the oldest sample still held.
            nextSeq_ = oldest > nextSeq_ ? oldest : nextSeq_ + 1;
        }
        if (nextSeq_ >= endSeq_) return false;
        ++nextSeq_;

        cryocooler_HistorySample message = cryocooler_HistorySample_init_zero;
        message.seq          = sample.seq;
        message.uptime_ms    = sample.uptimeMs;
        message.state_id     = sample.stateId;
        message.values_count = run_history::CHANNEL_COUNT;
        memcpy(message.values, sample.values, sizeof(sample.values));
        return encode(cryocooler_HistorySample_fields, &message);
    }

    bool encode(const pb_msgdesc_t* fields, const void* message) {
        pb_ostream_t stream = pb_ostream_from_buffer(pending_, sizeof(pending_));
        pendingPos_ = 0;
        pendingLen_ = pb_encode_ex(&stream, fields, message, PB_ENCODE_DELIMITED)
                    ? stream.bytes_written : 0;
        return pendingLen_ > 0;
    }

    // The header with all channel keys is the largest message; +3 for the length prefix.
    uint8_t  pending_[cryocooler_RunHistoryHeader_size + 3];
    size_t   pendingLen_ = 0;
    size_t   pendingPos_ = 0;
    uint32_t nextSeq_    = 0;
    uint32_t endSeq_     = 0;
};

void registerRoutes(AsyncWebServer& server) {
    server.on("/api/history", HTTP_GET, [](AsyncWebServerRequest* request) {
        if (!web_auth::allowDashboard(request)) return;
        if (!Module::isInitialized()) {
            request->send(503, "application/json", "{\"error\":\"run recorder unavailable\"}");
            return;
        }
        uint32_t fromSeq = 0;
        if (request->hasParam("from")) {
            fromSeq = strtoul(request->getParam("from")->value().c_str(), nullptr, 10);
        }
        auto stream = std::make_shared<HistoryStream>(fromSeq);
        AsyncWebServerResponse* response = request->beginChunkedResponse(
            "application/x-protobuf",
            [stream](uint8_t* buffer, size_t maxLen, size_t) { return stream->fill(buffer, maxLen); });
        response->addHeader("Cache-Control", "no-store");
        // Lets the Vite dev server read it; the WebSocket already serves this data to any origin.
        response->addHeader("Access-Control-Allow-Origin", "*");
        request->send(response);
    });
}

} // namespace run_recorder
