#include "modules/visual/tracers.hpp"

#include <iomanip>
#include <iostream>
#include <limits>

int main() {
    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
    for (opendrip::PlayerTracerView view; std::cin >> view.version; view = {}) {
        opendrip::PlayerArrowRecord player;
        opendrip::PlayerArrowSettings settings;
        bool unbobbed = false;
        bool fixed = false;
        bool roster = false;
        bool teammate = false;
        std::array<float, 3> fixed_color{}, roster_color{}, teammate_color{};
        std::cin >> view.perspective >> view.view_bobbing >> unbobbed >> view.partial_tick >> view.eye_height
                 >> view.yaw >> view.pitch >> view.walk_phase >> view.previous_walk_phase >> view.bob_amount
                 >> view.previous_bob_amount >> settings.mode >> settings.distance_limit >> settings.show_invisible
                 >> settings.color_by_distance >> settings.pulse_nearby >> settings.hide_onscreen
                 >> fixed >> roster >> teammate;
        for (double& value : view.model_view) std::cin >> value;
        if (unbobbed) {
            view.legacy_unbobbed_model_view.emplace();
            for (double& value : *view.legacy_unbobbed_model_view) std::cin >> value;
        }
        for (double& value : player.position) std::cin >> value;
        for (double& value : player.previous_position) std::cin >> value;
        std::cin >> player.distance_squared >> player.scaled_distance_squared >> player.height >> player.sneaking
                 >> player.invisible >> player.roster_match >> player.teammate >> player.associated;
        for (float& value : player.dynamic_rgb) std::cin >> value;
        for (float& value : fixed_color) std::cin >> value;
        for (float& value : roster_color) std::cin >> value;
        for (float& value : teammate_color) std::cin >> value;
        for (float& value : settings.associated_rgb) std::cin >> value;
        if (!std::cin) return 2;
        if (fixed) settings.fixed_rgb = fixed_color;
        if (roster) settings.roster_rgb = roster_color;
        if (teammate) settings.teammate_rgb = teammate_color;

        const auto tracer = opendrip::layout_player_tracer(player, view, settings);
        if (!tracer) {
            std::cout << "0\n";
            continue;
        }
        std::cout << '1';
        for (float value : tracer->model_view) std::cout << ' ' << value;
        for (float value : tracer->color) std::cout << ' ' << value;
        std::cout << '\n';
    }
}
