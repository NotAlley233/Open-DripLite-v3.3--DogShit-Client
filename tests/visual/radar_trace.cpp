#include "modules/visual/radar.hpp"

#include <iomanip>
#include <iostream>
#include <limits>

int main() {
    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
    opendrip::HudRadarView view{};
    opendrip::HudRadarPoint point{};
    int32_t radius;
    float scale;
    while (std::cin >> view.position.x >> view.position.y >> view.position.z >> view.yaw >> view.partial >>
           radius >> scale >> point.current.x >> point.current.y >> point.current.z >>
           point.previous.x >> point.previous.y >> point.previous.z) {
        const auto marker = opendrip::project_hud_radar_point(point, view, radius, scale);
        if (marker) {
            std::cout << marker->x << ' ' << marker->y << '\n';
        } else {
            std::cout << "none\n";
        }
    }
    return std::cin.eof() ? 0 : 1;
}
