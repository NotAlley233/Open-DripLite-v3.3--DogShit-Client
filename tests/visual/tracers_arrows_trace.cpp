#include "modules/visual/tracers_arrows.hpp"

#include <iomanip>
#include <iostream>
#include <limits>

int main() {
    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
    for (int version; std::cin >> version;) {
        opendrip::PlayerArrowRecord player;
        opendrip::PlayerArrowSettings settings;
        opendrip::FireballWarningCamera camera{};
        std::uint64_t now = 0;
        float width = 0;
        float height = 0;
        bool fixed = false;
        bool roster = false;
        bool teammate = false;
        std::array<float, 3> fixed_color{}, roster_color{}, teammate_color{};
        std::cin >> settings.mode >> settings.distance_limit >> settings.show_invisible >> settings.hide_onscreen
                 >> settings.color_by_distance >> settings.pulse_nearby >> fixed >> roster >> teammate
                 >> settings.scale_adjustment >> settings.distance_adjustment >> now >> width >> height
                 >> camera.partial >> camera.eye_height;
        for (double& value : camera.model_view) std::cin >> value;
        for (double& value : camera.projection) std::cin >> value;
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

        const auto arrow = opendrip::layout_player_arrow(player, camera, settings, version, width, height, now);
        if (arrow) {
            std::cout << "1 " << arrow->x << ' ' << arrow->y << ' ' << arrow->rotation << ' ' << arrow->width << ' '
                      << arrow->height << ' ' << arrow->red << ' ' << arrow->green << ' ' << arrow->blue << ' '
                      << arrow->alpha << '\n';
        } else {
            std::cout << "0\n";
        }
    }
}
