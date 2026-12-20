#pragma once

#include "../combat/backtrack.hpp"
#include "../combat/lag_range.hpp"
#include "../movement/fake_lag.hpp"

#include <cstring>

namespace opendrip {

// A view of enabled modules after the host has checked the thread and frame route.
// Queries may consume release counters; do not call them to preview a write.
struct NativeIoQuery {
    const NativeReadGate* read_gate = nullptr;
    PositionTrailCapture* trail = nullptr;
    WriteDelayState* range = nullptr;
    PositionTrailCaptureSettings trail_settings{};
    int32_t trail_delay_millis = 0;
    int32_t range_delay_millis = 0;
    bool input_allowed = false;
    bool hold_trail_reads = false;

    bool read_held() const noexcept {
        return (read_gate && read_gate->query(input_allowed)) ||
            (trail && trail->query_read(trail_settings, input_allowed, hold_trail_reads));
    }

    NativeWriteDelay write_delay(const std::function<int64_t()>& unix_microseconds) const {
        NativeWriteDelay result;
        int32_t trail_millis = 0;
        int32_t range_millis = 0;
        if (trail) {
            result.mode = trail->query_delay(input_allowed, trail_settings.alternate_sampling,
                                             trail_delay_millis, trail_millis);
        }
        if (range) {
            const auto mode = range->query_delay(input_allowed, range_delay_millis, range_millis,
                                                  unix_microseconds);
            if (mode != NativeWriteMode::timed) {
                result.mode = mode;
            }
        }
        // RVA 0x30d58 adds the signed contributions with a wrapping 32-bit add.
        const auto total = static_cast<uint32_t>(trail_millis) + static_cast<uint32_t>(range_millis);
        std::memcpy(&result.millis, &total, sizeof(total));
        return result;
    }
};

}
