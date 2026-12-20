#include "modules/visual/fireballs_warning.hpp"

#include <iomanip>
#include <iostream>
#include <limits>

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
    uint64_t now;
    int valid_camera;
    float width, height;
    opendrip::FireballWarning warning;
    warning.settings.enabled = 1;
    opendrip::FireballWarningCamera camera{};
    auto& settings = warning.settings;
    while (std::cin >> now >> valid_camera >> width >> height >> settings.mode >> settings.scale_adjustment >>
           settings.distance_adjustment >> settings.red >> settings.green >> settings.blue >> camera.partial) {
        for (auto& coordinate : camera.position) std::cin >> coordinate;
        for (auto& coefficient : camera.model_view) std::cin >> coefficient;
        for (auto& coefficient : camera.projection) std::cin >> coefficient;
        warning.camera = valid_camera ? std::optional(camera) : std::nullopt;
        std::size_t count = 0;
        std::cin >> count;
        warning.entities.resize(count);
        for (auto& entity : warning.entities) {
            for (auto* values : {&entity.position, &entity.previous, &entity.velocity,
                                 &entity.bounds_min, &entity.bounds_max}) {
                for (auto& coordinate : *values) std::cin >> coordinate;
            }
        }
        if (!std::cin) {
            return 1;
        }
        const auto layout = opendrip::layout_fireball_warning(warning, width, height, now);
        std::cout << layout.active;
        for (const auto& arrow : layout.arrows) {
            std::cout << ' ' << arrow.x << ' ' << arrow.y << ' ' << arrow.rotation << ' ' << arrow.width <<
                ' ' << arrow.height << ' ' << arrow.red << ' ' << arrow.green << ' ' << arrow.blue << ' ' << arrow.alpha;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
