#include "strafe.hpp"

#include <algorithm>

namespace opendrip {
namespace {

constexpr auto forward = Module39Binding::forward;
constexpr auto back = Module39Binding::back;

void apply_movement(int mask, const Module36Host& host) {
    if (mask == 1) {
        host.reconcile(host.context, forward);
        host.reconcile(host.context, back);
        return;
    }
    if (!(mask & 4)) {
        host.set_binding(host.context, forward, true, false);
    }
    if (!(mask & 2)) {
        host.set_binding(host.context, forward, false, true);
    }
    if (!(mask & 16)) {
        host.set_binding(host.context, back, true, false);
    }
    if (!(mask & 8)) {
        host.set_binding(host.context, back, false, false);
    }
    if ((mask & 6) == 6) {
        host.reconcile(host.context, forward);
    }
}

}

bool Module36::hit_eligible(const std::optional<Module36Hit>& hit) noexcept {
    if (!hit) {
        return false;
    }
    if (hit->local_hurt_time >= 9) {
        hit_count_ = 0;
        return false;
    }
    if (!hit->target) {
        target_id_ = -1;
        hit_count_ = 0;
        previous_hurt_time_ = 0;
        return false;
    }
    const auto& target = *hit->target;
    if (target_id_ == -1 || target.id != target_id_) {
        target_id_ = target.id;
        hit_count_ = 0;
        return false;
    }
    const auto elapsed = static_cast<uint32_t>(hit->local_age) - static_cast<uint32_t>(hit->last_attack_age);
    if (elapsed >= 16u && elapsed < 0x80000000u) {
        hit_count_ = 0;
        return false;
    }
    if (target.hurt_time > previous_hurt_time_) {
        ++hit_count_;
    }
    previous_hurt_time_ = target.hurt_time;
    return hit_count_ != 0 && hit_count_ < 0x80000000u;
}

void Module36::rearm(const Module36Options& options, const Module36Host& host) {
    const double low = static_cast<double>(random_());
    const double high = static_cast<double>(random_());
    const double unit = (high * 4294967296.0 + low) * 0x1p-64;
    const float multiplier = std::clamp(static_cast<float>(unit * 0.5 + 0.75), 0.75f, 1.25f);
    timing_.delay = static_cast<uint64_t>(static_cast<float>(options.interval_ticks) * multiplier * 50.0f);
    timing_.start = host.clock_millis(host.context);
}

void Module36::phase_one(const Module36Options& options, const Module36Host& host) {
    if (!host.interactable || !host.live_frame) {
        return;
    }
    const bool due = options.interval_ticks > 0 && timing_.start + timing_.delay <= host.clock_millis(host.context);
    host.select_target(host.context, 45.0f, options.range + 2.5f);
    const bool eligible = host.input_allowed(host.context, options) &&
        (!options.require_recent_hit || hit_eligible(host.hit(host.context)));
    if (!eligible) {
        deactivate(host);
    } else if (due || options.interval_ticks == 0) {
        apply_movement(host.movement_mask(host.context, options.range), host);
    }
    if (due) {
        rearm(options, host);
    }
}

void Module36::deactivate(const Module36Host& host) const {
    if (host.interactable) {
        host.reconcile(host.context, forward);
        host.reconcile(host.context, back);
    }
}

}
