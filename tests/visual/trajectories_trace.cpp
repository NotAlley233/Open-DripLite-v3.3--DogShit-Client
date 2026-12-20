#include "modules/visual/trajectories.hpp"

#include <iomanip>
#include <iostream>
#include <limits>
#include <string_view>

namespace {

using namespace opendrip;

struct StepInput {
    std::vector<int> wet;
    std::size_t index = 0;
};

bool check() {
    const TrajectoryPose pose{{0, 0, 0}, 0, 0, 1.5f};
    if (launch_held_trajectory({261, false, 0}, pose, false, false) ||
        launch_held_trajectory({1240, false, 0}, pose, false, true)) {
        return false;
    }
    const auto bow = launch_held_trajectory({832, false, 71990}, pose, true, false);
    const auto fireball = launch_held_trajectory({385, false, 0}, pose, false, false);
    const auto splash = launch_held_trajectory({-1, true, 0}, pose, true, false);
    if (!bow || !fireball || !splash || bow->velocity[2] != static_cast<double>(1.25f / 3.0f) * 3.0 ||
        !fireball->physics.accelerated || splash->velocity[1] <= 0) {
        return false;
    }
    const TrajectoryQueries collision{
        nullptr,
        [](void*, const TrajectoryPosition& from, const TrajectoryPosition&, double diameter)
            -> std::optional<TrajectoryHit> {
            return diameter == 0.5 ? std::optional(TrajectoryHit{from, 42, {}, {}}) : std::nullopt;
        },
        nullptr,
    };
    const auto path = trace_trajectory(*bow, collision);
    return path.points.size() == 1 && path.points.front().position == bow->origin && path.hit && path.hit->entity_id == 42;
}

int steps() {
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    TrajectoryLaunch launch{};
    std::size_t count;
    while (std::cin >> count) {
        auto& origin = launch.origin;
        auto& v = launch.velocity;
        auto& physics = launch.physics;
        if (count > trajectory_step_limit ||
            !(std::cin >> origin[0] >> origin[1] >> origin[2] >> v[0] >> v[1] >> v[2] >> physics.gravity >>
              physics.air_drag >> physics.water_drag >> physics.accelerated)) {
            return 1;
        }
        StepInput input{std::vector<int>(count)};
        for (auto& wet : input.wet) {
            if (!(std::cin >> wet)) {
                return 1;
            }
        }
        const TrajectoryQueries queries{
            &input, nullptr,
            [](void* context, const TrajectoryPosition&) {
                auto& steps = *static_cast<StepInput*>(context);
                return steps.wet[steps.index++] != 0;
            },
        };
        const auto path = trace_trajectory(launch, queries, count);
        for (const auto& point : path.points) {
            std::cout << point.position[0] << ' ' << point.position[1] << ' ' << point.position[2] << ' '
                      << point.drag << ' ';
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

}

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view(argv[1]) == "--check") {
        return check() ? 0 : 1;
    }
    return steps();
}
