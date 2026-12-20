#include "modules/visual/target_indicator.hpp"

#include <iomanip>
#include <iostream>
#include <limits>

namespace {

using namespace opendrip;

bool read(std::array<double, 3>& position) {
    return static_cast<bool>(std::cin >> position[0] >> position[1] >> position[2]);
}

bool run(int mode) {
    AssociatedMarkerInput input;
    input.mode = mode;
    auto& pose = input.box;
    if (!(std::cin >> input.legacy >> input.partial_tick >> input.frame_millis >> input.target_height >>
          pose.eye_height >> pose.yaw >> pose.pitch >> pose.camera_mode >> pose.small_offset >>
          pose.nearby_player_offset) ||
        !read(input.target_previous_position) || !read(input.target_position) ||
        !read(input.camera_position) || !read(pose.player_position)) {
        return false;
    }
    bool override_view = false;
    std::array<float, 2> rotation{};
    if (!(std::cin >> override_view >> rotation[0] >> rotation[1])) {
        return false;
    }
    if (override_view) {
        pose.view_rotation_override = rotation;
    }
    input.rgb = {0.25f, 0.5f, 0.75f};

    const auto marker = make_associated_marker(input);
    if (const auto* pulse = std::get_if<AssociatedMarkerPulse>(&marker)) {
        for (const auto axis : pulse->center) {
            std::cout << axis << ' ';
        }
        std::cout << pulse->height << ' ' << pulse->direction;
    } else {
        const auto& box = std::get<AssociatedMarkerBox>(marker);
        for (const auto value : box.model) {
            std::cout << value << ' ';
        }
    }
    std::cout << '\n';
    return true;
}

}

int main() {
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    int mode;
    while (std::cin >> mode) {
        if (!run(mode)) {
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}
