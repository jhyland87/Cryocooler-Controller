/**
 * @file run_history_ring.cpp
 * @brief Fixed-capacity ring of run recorder samples.
 */

#include "run_history_ring.h"

#include <cstring>

namespace run_history {

uint16_t sampleCheck(const Sample& sample) {
    uint32_t sumLow  = 0;
    uint32_t sumHigh = 0;
    const auto add = [&](const void* data, size_t length) {
        const auto* bytes = static_cast<const uint8_t*>(data);
        for (size_t index = 0; index < length; ++index) {
            sumLow  = (sumLow + bytes[index]) % 255u;
            sumHigh = (sumHigh + sumLow) % 255u;
        }
    };
    add(&sample.seq, sizeof(sample.seq));
    add(&sample.uptimeMs, sizeof(sample.uptimeMs));
    add(&sample.stateId, sizeof(sample.stateId));
    add(sample.values, sizeof(sample.values));
    // +1 so memory that is all zeros never passes.
    return static_cast<uint16_t>(((sumHigh << 8) | sumLow) + 1u);
}

void Ring::attach(Sample* storage, uint32_t capacity) {
    storage_  = storage;
    capacity_ = capacity;
    endSeq_   = 0;
}

uint32_t Ring::push(uint32_t uptimeMs, int8_t stateId, const float* values) {
    const uint32_t seq = endSeq_;
    Sample& slot  = storage_[seq % capacity_];
    slot.seq      = seq;
    slot.uptimeMs = uptimeMs;
    slot.stateId  = stateId;
    memcpy(slot.values, values, sizeof(slot.values));
    slot.check    = sampleCheck(slot);
    ++endSeq_;
    return seq;
}

uint32_t Ring::restore(Sample* storage, uint32_t capacity) {
    attach(storage, capacity);
    if (!isAttached()) return 0;

    // The newest sample that is intact and sits in the slot its seq maps to.
    bool     found  = false;
    uint32_t newest = 0;
    for (uint32_t slot = 0; slot < capacity_; ++slot) {
        const Sample& sample = storage_[slot];
        if (sample.seq % capacity_ != slot || sample.check != sampleCheck(sample)) continue;
        if (!found || sample.seq > newest) newest = sample.seq;
        found = true;
    }
    if (!found) return 0;
    endSeq_ = newest + 1;

    // Anything else in the window must not be read back: give it a seq that
    // copyAt() can never ask this slot for.
    uint32_t kept = 0;
    for (uint32_t seq = oldestSeq(); seq < endSeq_; ++seq) {
        Sample& sample = storage_[seq % capacity_];
        if (sample.seq == seq && sample.check == sampleCheck(sample)) {
            ++kept;
        } else {
            sample.seq = seq + 1;
        }
    }
    return kept;
}

uint32_t Ring::oldestSeq() const {
    return endSeq_ > capacity_ ? endSeq_ - capacity_ : 0;
}

bool Ring::copyAt(uint32_t seq, Sample& out) const {
    if (!isAttached()) return false;
    if (seq < oldestSeq() || seq >= endSeq_) return false;
    const Sample& slot = storage_[seq % capacity_];
    if (slot.seq != seq) return false;  // not kept by restore()
    out = slot;
    return true;
}

} // namespace run_history
