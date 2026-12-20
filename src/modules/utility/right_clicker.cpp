#include "right_clicker.hpp"

#include <algorithm>

namespace opendrip {
namespace {

bool item_allows_click(const Module34Options& options, const Module34Frame& frame) {
    if (!options.blocks_only && !options.wool_only && !options.throwables_only) {
        return true;
    }
    return (options.throwables_only && frame.has_selected_stack && frame.throwable) ||
           (options.wool_only && frame.wool) ||
           (options.blocks_only && frame.block && frame.remaining_use_ticks == 0);
}

float draw_hold_fraction(const Module34Sources& sources) {
    double limit = std::max(sources.hold_fraction(sources.context), 0.01);
    double draw;
    int attempts = 0;
    do {
        draw = sources.hold_fraction(sources.context);
        if (++attempts == 50) {
            limit = std::clamp(limit * 0.8, 0.1, 1.0);
            attempts = 0;
        }
    } while (limit >= draw);
    return static_cast<float>(draw * static_cast<double>(0.85f)) + 0.05f;
}

uint64_t interval_millis(float fraction, float rate) {
    const float value = fraction * 1000.0f / rate;
    const double delay = value < 1.0f ? 1.0 : value;
    return delay >= 0.0 && delay < 0x1p64 ? static_cast<uint64_t>(delay) : uint64_t{1} << 63;
}

}

void Module34::phase_five(const Module34Options& options, const Module34Frame& frame, const Module34Sources& sources) {
    state_.interactable = frame.interactable;
    const bool inventory = frame.player_inventory;
    if (!frame.has_local_player || !frame.has_world || !frame.has_settings ||
        (!frame.interactable && !(options.shift_inventory && inventory && frame.shift_down))) {
        restore(frame.right_down, sources);
        return;
    }
    if (inventory) {
        if (frame.hotbar_full) {
            return;
        }
    } else if (!item_allows_click(options, frame) || (options.pause_while_left && frame.left_down)) {
        restore(frame.right_down, sources);
        return;
    }

    if (!state_.physical_down && frame.right_down && options.startup_delay_ms > 0) {
        if (!state_.waiting_for_start) {
            state_.waiting_for_start = true;
            state_.start = sources.millis(sources.context);
            state_.delay = static_cast<uint64_t>(options.startup_delay_ms);
        } else if (state_.start + state_.delay > sources.millis(sources.context)) {
            return;
        } else {
            state_.waiting_for_start = false;
        }
    } else {
        state_.waiting_for_start = false;
    }
    if (state_.start + state_.delay > sources.millis(sources.context)) {
        return;
    }

    if (state_.physical_down && frame.right_down) {
        state_.effective_down = !state_.effective_down;
        sources.post_right(sources.context, state_.effective_down);
        schedule(options.rate, sources);
        state_.restored = false;
    } else if (state_.effective_down) {
        state_.effective_down = false;
        sources.post_right(sources.context, false);
        schedule(options.rate, sources);
        state_.restored = false;
    } else if (!state_.physical_down) {
        state_.effective_down = frame.right_down;
        schedule(options.rate, sources);
    }
    state_.physical_down = frame.right_down;
}

void Module34::deactivate(bool physical_right, const Module34Sources& sources) {
    restore(physical_right, sources);
}

void Module34::restore(bool physical_right, const Module34Sources& sources) {
    if (!state_.interactable || state_.restored) {
        return;
    }
    if (state_.effective_down != physical_right) {
        state_.effective_down = physical_right;
        sources.post_right(sources.context, physical_right);
    }
    state_.restored = true;
}

void Module34::schedule(float rate, const Module34Sources& sources) {
    const bool pressed = state_.effective_down;
    if (!pressed || state_.rate == 0.0f) {
        const double below = sources.unit(sources.context) * static_cast<double>(0.8f) + static_cast<double>(1.3f);
        const double above = sources.unit(sources.context) * static_cast<double>(0.6f) + 2.0;
        const double low = static_cast<double>(rate) - below;
        const double high = static_cast<double>(rate) + above;
        const double mix = sources.rate_mix(sources.context, pressed);
        state_.rate = static_cast<float>((high - low) * mix + low);
        if (!pressed) {
            state_.hold_fraction = draw_hold_fraction(sources);
        }
    }

    const float fraction = pressed ? state_.hold_fraction : 1.0f - state_.hold_fraction;
    state_.delay = interval_millis(fraction, state_.rate);
    state_.start = sources.millis(sources.context);
}

}
