#include "modules/visual/freelook_distance.hpp"

#include <iomanip>
#include <iostream>
#include <limits>

namespace {

using namespace opendrip;

struct Rays {
    int pattern;
    int count = 0;

    static std::optional<ViewPosition> hit(void* context, const ViewPosition& start, const ViewPosition& end) {
        auto& rays = *static_cast<Rays*>(context);
        for (const double axis : start) {
            std::cout << axis << ' ';
        }
        for (const double axis : end) {
            std::cout << axis << ' ';
        }
        const int index = rays.count++ % 8;
        if (rays.pattern && (index == 0 || index == 3 || index == 7)) {
            const double fraction = index == 0 ? 0.625 : index == 3 ? 1.25 : 0.3125;
            return ViewPosition{start[0] + (end[0] - start[0]) * fraction,
                                start[1] + (end[1] - start[1]) * fraction,
                                start[2] + (end[2] - start[2]) * fraction};
        }
        return std::nullopt;
    }
};

bool trace_distances(ViewOverrideDistance& camera) {
    ViewPosition eye;
    ViewRotation physical, display;
    float multiplier;
    bool bypass;
    Rays rays{};
    if (!(std::cin >> eye[0] >> eye[1] >> eye[2] >> physical.yaw >> physical.pitch >> display.yaw >> display.pitch >>
          multiplier >> bypass >> rays.pattern)) {
        return false;
    }
    const auto distance = camera.sample(eye, physical, display, multiplier, bypass, {&rays, Rays::hit});
    std::cout << rays.count << ' ' << distance.physical << ' ' << distance.display << '\n';
    return true;
}

}

int main() {
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    opendrip::ViewOverrideDistance camera;
    char operation;
    while (std::cin >> operation) {
        switch (operation) {
        case 'r':
            camera.reset();
            break;
        case 'w': {
            int32_t delta;
            bool enabled;
            if (!(std::cin >> delta >> enabled)) {
                return 1;
            }
            std::cout << camera.add_wheel(delta, enabled) << '\n';
            break;
        }
        case 'd':
            if (!trace_distances(camera)) {
                return 1;
            }
            break;
        default:
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}
