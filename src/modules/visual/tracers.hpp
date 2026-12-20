#pragma once

#include "tracers_arrows.hpp"

namespace opendrip {

struct PlayerTracerView {
    std::array<double, 16> model_view{};
    float partial_tick = 0;
    float eye_height = 0;
    float yaw = 0;
    float pitch = 0;
    int version = 0;
    int perspective = 0;
    bool view_bobbing = false;
    float walk_phase = 0;
    float previous_walk_phase = 0;
    float bob_amount = 0;
    float previous_bob_amount = 0;
    // The legacy renderer captures this after evaluating its camera with view bobbing disabled.
    std::optional<std::array<double, 16>> legacy_unbobbed_model_view;
};

struct PlayerTracer {
    std::array<float, 16> model_view;
    std::array<float, 4> color;
};

std::optional<PlayerTracer> layout_player_tracer(const PlayerArrowRecord& player, const PlayerTracerView& view,
                                                const PlayerArrowSettings& settings);

}
