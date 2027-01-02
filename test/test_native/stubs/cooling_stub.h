/**
 * @file cooling_stub.h
 * @brief Test-only view of what cooling_stub.cpp recorded.
 */

#pragma once

#include <stdint.h>

namespace cooling_stub {

/** @return the last raw duty written to the pump, 0 after disable(). */
uint8_t pumpDuty();

} // namespace cooling_stub
