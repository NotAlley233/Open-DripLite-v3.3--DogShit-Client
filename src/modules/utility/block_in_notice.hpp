#pragma once

#include "block_in_interlock.hpp"

#include <opendrip/hud_notice.h>

#include <optional>
#include <utility>

namespace opendrip {

enum class Module39NoticeReason : uint32_t {
    none,
    reason_one,
    obstruction,
    missed_ray,
};

enum class Module39NoticeBody { reason_one, target_skipped };

struct Module39NoticeRequest {
    static constexpr uint32_t kind = 0x19b0e80d;
    static constexpr uint8_t glyph = ' ';
    static constexpr uint64_t duration_millis = 2500;

    Module39NoticeBody body;

    std::optional<OpenDripHudNoticeEventV1> hud_event(bool lowercase) const noexcept {
        if (body == Module39NoticeBody::reason_one) {
            // Self-filled producer: the original writer is outside the captured
            // executable section. Module 39 +0xba0 supplies the reason-one text.
            return OpenDripHudNoticeEventV1{sizeof(OpenDripHudNoticeEventV1), "Block-in", "Not enough blocks",
                                           kind, glyph, lowercase};
        }
        if (body != Module39NoticeBody::target_skipped) {
            return std::nullopt;
        }
        // Reasons two and three share Module 39 +0xbb0.
        return OpenDripHudNoticeEventV1{sizeof(OpenDripHudNoticeEventV1), "Block-in", "Failed to find path",
                                       kind, glyph, lowercase};
    }
};

class Module39Notice {
public:
    void begin() noexcept { reason_ = Module39NoticeReason::none; }

    void record(Module39NoticeReason reason) noexcept {
        if (reason_ == Module39NoticeReason::none) {
            reason_ = reason;
        }
    }

    // Self-filled completion path: queue a reason without waiting for a state
    // transition when the caller has already established the idle completion.
    void force(Module39NoticeReason reason) noexcept {
        if (reason == Module39NoticeReason::reason_one) {
            pending_ = Module39NoticeRequest{Module39NoticeBody::reason_one};
        } else if (reason == Module39NoticeReason::obstruction || reason == Module39NoticeReason::missed_ray) {
            pending_ = Module39NoticeRequest{Module39NoticeBody::target_skipped};
        }
    }

    void advance(Module39State before, Module39State after) noexcept {
        if (before == Module39State::idle) {
            return;
        }
        const auto reason = std::exchange(reason_, Module39NoticeReason::none);
        if (after != Module39State::idle) {
            return;
        }
        switch (reason) {
        case Module39NoticeReason::reason_one:
            pending_ = Module39NoticeRequest{Module39NoticeBody::reason_one};
            break;
        case Module39NoticeReason::obstruction:
        case Module39NoticeReason::missed_ray:
            pending_ = Module39NoticeRequest{Module39NoticeBody::target_skipped};
            break;
        case Module39NoticeReason::none:
            break;
        }
    }

    std::optional<Module39NoticeRequest> take() noexcept { return std::exchange(pending_, std::nullopt); }

private:
    Module39NoticeReason reason_ = Module39NoticeReason::none;
    std::optional<Module39NoticeRequest> pending_;
};

}
