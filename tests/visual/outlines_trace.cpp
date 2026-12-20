#include "modules/visual/outlines.hpp"
#include "modules/visual/player_esp_skeleton.hpp"

#include <iomanip>
#include <iostream>
#include <limits>

namespace {

template <typename Values>
void read(Values& values) {
    for (auto& value : values) {
        std::cin >> value;
    }
}

template <typename Values>
void print(const Values& values) {
    for (const auto value : values) {
        std::cout << ' ' << value;
    }
}

}

int main() {
    using namespace opendrip;
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    PlayerModelSettings settings{};
    while (std::cin >> settings.distance_limit) {
        PlayerSkeletonRecord record{};
        PlayerSkeletonView view{};
        bool roster_override = false;
        bool teammate_override = false;
        std::array<float, 3> roster_rgb{}, teammate_rgb{};
        std::cin >> settings.show_invisible >> settings.hide_excluded >> settings.fixed_rgb >>
            roster_override >> teammate_override;
        read(settings.rgb);
        read(settings.associated_rgb);
        read(roster_rgb);
        read(teammate_rgb);
        read(record.dynamic_rgb);
        settings.roster_rgb = roster_override ? std::optional{roster_rgb} : std::nullopt;
        settings.teammate_rgb = teammate_override ? std::optional{teammate_rgb} : std::nullopt;
        std::cin >> view.partial_tick;
        read(view.origin);
        for (auto& plane : view.frustum) {
            read(plane);
        }
        read(record.position);
        read(record.previous_position);
        std::cin >> record.scaled_distance_squared >> record.body_yaw >> record.previous_body_yaw >>
            record.walk_position >> record.walk_speed >> record.previous_walk_speed >>
            record.swing_progress >> record.previous_swing_progress >> record.yaw >> record.previous_yaw >>
            record.pitch >> record.previous_pitch >> record.ticks_existed >> record.left_hand_holding_item >>
            record.right_hand_holding_item >> record.aiming_bow >> record.sneaking >> record.excluded >>
            record.teammate >> record.roster_match >> record.associated >> record.invisible;
        if (!std::cin) {
            return 1;
        }

        const auto model = layout_player_model(record, view, settings);
        std::cout << (model ? model->parts.size() : 0);
        print(player_model_gpu_color(record, settings));
        if (model) {
            print(model->color);
            for (const auto& part : model->parts) {
                print(part);
            }
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
