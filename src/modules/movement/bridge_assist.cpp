#include "bridge_assist.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace opendrip {
namespace {

constexpr int32_t sneak_slot = 7;
constexpr int32_t forward_slot = 2;
constexpr int32_t back_slot = 4;
constexpr int32_t left_slot = 3;
constexpr int32_t right_slot = 5;
constexpr float maximum_edge_distance = 0.28f;

int32_t truncate_to_int(double value) noexcept {
    constexpr auto minimum = std::numeric_limits<int32_t>::min();
    if (!(value >= static_cast<double>(minimum) && value < 2147483648.0)) {
        return minimum;
    }
    return static_cast<int32_t>(value);
}

int32_t floor_to_int(double value) noexcept {
    return truncate_to_int(std::floor(value));
}

bool holds_block(const Module13Host& host) {
    if (!host.main_hand) {
        return false;
    }
    const auto main_hand = host.main_hand(host.context);
    return main_hand == Module13MainHand::Block ||
           (main_hand == Module13MainHand::Other && host.offhand_block && host.offhand_block(host.context));
}

std::optional<bool> needs_sneak(const Module13Host& host, float edge_distance) {
    if (!host.binding_pressed || !host.geometry || !host.block_is_air) {
        return std::nullopt;
    }

    const bool forward_pressed = host.binding_pressed(host.context, forward_slot);
    const bool back_pressed = host.binding_pressed(host.context, back_slot);
    const bool left_pressed = host.binding_pressed(host.context, left_slot);
    const bool right_pressed = host.binding_pressed(host.context, right_slot);
    float forward = (forward_pressed ? 0.98f : 0.0f) - (back_pressed ? 0.98f : 0.0f);
    float strafe = (left_pressed ? 0.98f : 0.0f) - (right_pressed ? 0.98f : 0.0f);

    Module13Geometry geometry;
    if (!host.geometry(host.context, forward != 0.0f || strafe != 0.0f, geometry)) {
        return std::nullopt;
    }
    if (geometry.sneaking) {
        forward *= 0.3f;
        strafe *= 0.3f;
    }

    const float length_squared = (strafe * strafe) + (forward * forward);
    if (length_squared >= 0.0001f) {
        const float length = std::max(1.0f, std::sqrt(length_squared));
        const float speed = (geometry.movement_speed * 0.9999998211860657f) / length;
        forward *= speed;
        strafe *= speed;
    }

    const float radians = (geometry.yaw * 3.1415927410125732f) / 180.0f;
    const float cosine = static_cast<float>(std::cos(static_cast<double>(radians)));
    const float sine = static_cast<float>(std::sin(static_cast<double>(radians)));
    const float offset_x = (strafe * cosine) - (forward * sine);
    const float offset_z = (forward * cosine) + (strafe * sine);
    const double predicted_x = geometry.position[0] + (static_cast<double>(offset_x) + geometry.velocity_x);
    const double predicted_z = geometry.position[2] + (static_cast<double>(offset_z) + geometry.velocity_z);
    const int32_t min_x = floor_to_int(predicted_x - edge_distance);
    const int32_t min_z = floor_to_int(predicted_z - edge_distance);
    const int32_t max_x = floor_to_int(predicted_x + edge_distance);
    const int32_t max_z = floor_to_int(predicted_z + edge_distance);
    const int32_t y = floor_to_int(geometry.bounds_min_y - 1.0);
    for (int64_t x = min_x; x <= max_x; ++x) {
        for (int64_t z = min_z; z <= max_z; ++z) {
            if (!host.block_is_air(host.context, static_cast<int32_t>(x), y, static_cast<int32_t>(z)).value_or(true)) {
                return false;
            }
        }
    }
    return true;
}

}

Module13::Module13(uint32_t seed) noexcept : random_(seed) {}

double Module13::random_unit() noexcept {
    const double low = static_cast<double>(random_());
    const double high = static_cast<double>(random_());
    return (high * 0x1p32 + low) * 0x1p-64;
}

float Module13::sample_edge_distance(const Module13Options& options) noexcept {
    const float setting = options.edge_distance;
    const float distance = setting > maximum_edge_distance ? maximum_edge_distance : (setting < 0.0f ? 0.0f : setting);
    if (options.mode != 0) {
        return distance;
    }

    const float lower = distance - 0.2f;
    const float upper = distance + 0.2f;
    const float minimum = lower < 0.0f ? 0.0f : lower;
    const float maximum = upper > maximum_edge_distance ? maximum_edge_distance : upper;
    const double range = static_cast<double>(maximum - minimum);
    const float sample = static_cast<float>((random_unit() * range) + minimum);
    const float at_least_minimum = sample > minimum ? sample : minimum;
    return at_least_minimum < maximum ? at_least_minimum : maximum;
}

int32_t Module13::sample_release_ticks(int32_t delay) noexcept {
    if (delay == 0) {
        return 0;
    }
    const auto minimum = static_cast<int32_t>(static_cast<uint32_t>(delay) - 1u);
    const auto maximum = static_cast<int32_t>(static_cast<uint32_t>(delay) + 1u);
    const int32_t sample = truncate_to_int((random_unit() * 2.0) + static_cast<double>(minimum));
    return std::min(std::max(sample, minimum), maximum);
}

bool Module13::gate(const Module13Options& options, const Module13Frame& frame, const Module13Host& host) {
    if (!frame.player_available || !frame.world_available || !frame.settings_available) {
        return false;
    }
    if (!frame.input_available) {
        state_.holding_block = false;
        state_.input_counter = Module13State::initial_input_counter;
        return false;
    }
    if (!host.physical_sneak) {
        return false;
    }
    const auto physical = host.physical_sneak(host.context);
    if (!physical) {
        return false;
    }
    state_.physical_down = *physical;
    if ((options.require_physical_sneak && !*physical) || (options.require_on_ground && !frame.on_ground)) {
        return false;
    }
    return state_.auto_sneak || !(frame.pitch < 70.0f);
}

void Module13::set_sneak(const Module13Frame& frame, const Module13Host& host, bool pressed) {
    if (frame.input_available && frame.settings_available && host.set_sneak && host.set_sneak(host.context, pressed)) {
        state_.auto_sneak = false;
        state_.key_down = pressed;
    }
}

void Module13::reset(const Module13Frame& frame, const Module13Host& host) {
    state_.auto_sneak = false;
    if (!frame.settings_available || !host.physical_sneak) {
        return;
    }
    const auto physical = host.physical_sneak(host.context);
    if (physical && *physical != state_.key_down) {
        set_sneak(frame, host, *physical);
    }
}

void Module13::deactivate(const Module13Frame& frame, const Module13Host& host) {
    reset(frame, host);
    state_.holding_block = false;
    state_.input_counter = 999;
}

void Module13::window_press_released() noexcept {
    state_.auto_sneak = false;
    state_.key_down = false;
}

void Module13::update_edge(const Module13Options& options, const Module13Frame& frame, const Module13Host& host) {
    if (state_.edge_distance == 0.0f) {
        state_.edge_distance = sample_edge_distance(options);
    }

    const auto edge = needs_sneak(host, state_.edge_distance);
    if (!edge) {
        return;
    }
    if (*edge) {
        if (!state_.key_down) {
            set_sneak(frame, host, true);
            state_.auto_sneak = true;
            state_.release_ticks = sample_release_ticks(options.release_delay);
        }
    } else if (state_.key_down) {
        const int32_t ticks = state_.release_ticks;
        state_.release_ticks = static_cast<int32_t>(static_cast<uint32_t>(ticks) - 1u);
        if (ticks <= 1) {
            set_sneak(frame, host, false);
            state_.edge_distance = sample_edge_distance(options);
        }
    }
}

void Module13::phase_one(const Module13Options& options, const Module13Frame& frame, const Module13Host& host) {
    if (!gate(options, frame, host)) {
        reset(frame, host);
        return;
    }
    if (holds_block(host)) {
        state_.holding_block = true;
        state_.binding_down = host.binding_pressed && host.binding_pressed(host.context, sneak_slot);
        update_edge(options, frame, host);
        return;
    }
    if ((!state_.holding_block && state_.binding_down && !state_.physical_down) ||
        (state_.holding_block && !state_.binding_down && state_.physical_down)) {
        set_sneak(frame, host, state_.holding_block);
    }
}

}
