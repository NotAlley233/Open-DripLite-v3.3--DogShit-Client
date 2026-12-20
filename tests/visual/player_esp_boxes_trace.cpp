#include "modules/visual/player_esp_boxes.hpp"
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
    PlayerBoxSettings settings{};
    while (std::cin >> settings.mode) {
        PlayerSkeletonRecord record{};
        std::array<std::array<float, 4>, 6> frustum{};
        std::array<float, 3> roster_rgb{}, teammate_rgb{}, dynamic_rgb{};
        bool roster_override = false;
        bool teammate_override = false;
        std::cin >> settings.effect_mode >> settings.outline_width >> settings.distance_limit >>
            settings.show_invisible >> settings.hide_excluded >> settings.fixed_gpu_rgb >>
            roster_override >> teammate_override;
        read(settings.rgb);
        read(settings.associated_rgb);
        read(roster_rgb);
        read(teammate_rgb);
        read(dynamic_rgb);
        settings.roster_rgb = roster_override ? std::optional{roster_rgb} : std::nullopt;
        settings.teammate_rgb = teammate_override ? std::optional{teammate_rgb} : std::nullopt;
        for (auto& plane : frustum) {
            read(plane);
        }
        read(record.position);
        read(record.previous_position);
        std::cin >> record.scaled_distance_squared >> record.sneaking >> record.excluded >>
            record.teammate >> record.roster_match >> record.associated >> record.invisible;
        if (!std::cin) {
            return 1;
        }

        const auto style = player_box_style(settings);
        std::cout << style.composite_count;
        for (std::size_t pass = 0; pass < style.composite_count; ++pass) {
            const auto& values = style.composite[pass];
            print(std::array{values.alpha, values.alpha_scale, values.outline_width,
                             static_cast<float>(values.outline_only)});
        }
        const auto box = layout_player_box(record, frustum, settings);
        print(std::array{static_cast<int>(box.has_value())});
        if (box) {
            print(box->color);
            print(box->model);
        }
        print(player_box_gpu_color(record, dynamic_rgb, settings));
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
