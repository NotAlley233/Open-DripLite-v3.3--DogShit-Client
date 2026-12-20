#include "modules/visual/trajectories.hpp"
#include "modules/visual/trajectories_color.hpp"

#include <iomanip>
#include <iostream>

int main() {
    using namespace opendrip;

    std::cout << std::hexfloat;
    std::size_t point_count;
    while (std::cin >> point_count) {
        bool show_entity, has_entity;
        float strength;
        if (point_count > trajectory_step_limit || !(std::cin >> show_entity >> has_entity >> strength)) {
            return 1;
        }

        TrajectoryLinePalette palette;
        for (auto* rgb : {&palette.base, &palette.distant, &palette.charging, &palette.entity}) {
            if (!(std::cin >> (*rgb)[0] >> (*rgb)[1] >> (*rgb)[2])) {
                return 1;
            }
        }
        TrajectoryPath path{};
        path.points.resize(point_count);
        for (auto& point : path.points) {
            auto& [x, y, z] = point.position;
            if (!(std::cin >> x >> y >> z)) {
                return 1;
            }
        }
        if (has_entity) {
            auto& [x, y, z] = path.hit.emplace().entity_position.emplace();
            if (!(std::cin >> x >> y >> z)) {
                return 1;
            }
        }

        const auto color = trajectory_line_color(path, palette, strength, show_entity);
        for (const auto channel : color.rgb) {
            std::cout << channel << ' ';
        }
        std::cout << color.alpha << ' ' << color.distance << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
