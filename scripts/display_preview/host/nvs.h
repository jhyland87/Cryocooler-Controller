/**
 * @file nvs.h
 * @brief NVS holding only a touch calibration, so the pages draw as on a calibrated panel.
 */

#pragma once

#include <stddef.h>
#include <string.h>

#include "display_ui.h"

typedef int esp_err_t;
typedef int nvs_handle_t;
enum nvs_open_mode_t { NVS_READONLY, NVS_READWRITE };
static constexpr esp_err_t ESP_OK = 0;

inline esp_err_t nvs_open(const char* /*name*/, nvs_open_mode_t /*mode*/, nvs_handle_t* handle) {
    *handle = 1;
    return ESP_OK;
}
inline esp_err_t nvs_get_blob(nvs_handle_t /*handle*/, const char* /*key*/, void* value,
                              size_t* length) {
    const display_ui::TouchCalibration calibration = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    if (*length < sizeof(calibration)) { return -1; }
    memcpy(value, &calibration, sizeof(calibration));
    *length = sizeof(calibration);
    return ESP_OK;
}
inline esp_err_t nvs_set_blob(nvs_handle_t, const char*, const void*, size_t) { return ESP_OK; }
inline esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }
inline void nvs_close(nvs_handle_t) {}
