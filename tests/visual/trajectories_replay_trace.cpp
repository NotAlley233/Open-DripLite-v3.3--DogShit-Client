#include "modules/visual/trajectories_replay.hpp"

#include <iomanip>
#include <iostream>
#include <limits>

namespace {

using namespace opendrip;

bool read(TrajectoryPosition& position) {
    return static_cast<bool>(std::cin >> position[0] >> position[1] >> position[2]);
}

void print(const TrajectoryPosition& position) {
    for (const auto axis : position) {
        std::cout << ' ' << axis;
    }
}

struct Draw {
    std::optional<TrajectoryPosition> sample;
    std::optional<std::array<TrajectoryPosition, 2>> ray;
    int32_t entity = -1;
    float fraction = -1.0f;
};

bool replay_case(int marker) {
    TrajectoryHeldItem item{};
    TrajectoryPose pose{};
    TrajectoryPosition camera{};
    std::size_t count = 0;
    std::size_t draws = 0;
    bool modern = false;
    bool preview_bow = false;
    if (!(std::cin >> item.id >> modern >> item.splash >> item.remaining >> preview_bow >> pose.yaw >> pose.pitch >>
          pose.eye_height) || !read(pose.position) || !read(camera) || !(std::cin >> count >> draws)) {
        return false;
    }
    TrajectoryHeldReplayState state{};
    const auto launch = launch_held_trajectory(item, pose, modern, preview_bow, &state);
    if (!launch) {
        return false;
    }
    TrajectoryPath path{launch->origin, std::vector<TrajectoryPoint>(count), std::nullopt};
    for (auto& point : path.points) {
        if (!read(point.position) || !(std::cin >> point.drag)) {
            return false;
        }
    }
    const TrajectoryPosition intersection{0.125, 1.75, 0};
    const TrajectoryBlockHit block{{7, 8, 9}, {0, 0, 1}};
    if (marker == 1) {
        path.hit = TrajectoryHit{intersection, -1, block, std::nullopt};
    } else if (marker == 2) {
        path.hit = TrajectoryHit{intersection, 42, std::nullopt, TrajectoryBounds{{2, 3, 4}, {3, 5, 5}},
                                 TrajectoryPosition{2.5, 3, 4.5}};
    }
    const auto relative_camera = trajectory_held_camera_position(camera, pose.yaw);
    for (std::size_t index = 0; index < draws; ++index) {
        float partial_tick;
        bool responds;
        TrajectoryPosition response{};
        if (!(std::cin >> partial_tick >> responds) || !read(response)) {
            return false;
        }
        Draw draw;
        if (responds) {
            draw.sample = response;
        }
        const TrajectoryReplayQueries queries{
            &draw,
            [](void* context, const TrajectoryPosition& from, const TrajectoryPosition& to) {
                auto& draw = *static_cast<Draw*>(context);
                draw.ray = std::array{from, to};
                return draw.sample;
            },
            [](void* context, int32_t id, float fraction) {
                auto& draw = *static_cast<Draw*>(context);
                draw.entity = id;
                draw.fraction = fraction;
                return draw.sample;
            },
        };
        const auto replay = replay_held_trajectory(path, pose, partial_tick, state, queries);
        const bool renders_block = replay.hit && replay.hit->block;
        const bool renders_entity = replay.hit && replay.hit->entity_position;
        if ((marker == 1 && (!path.hit->block || path.hit->block->cell != block.cell ||
                             path.hit->block->normal != block.normal)) ||
            (marker == 2 && (path.hit->entity_id != 42 || path.hit->position != intersection))) {
            return false;
        }
        std::cout << replay.points.size();
        for (const auto& point : replay.points) {
            for (std::size_t axis = 0; axis < point.position.size(); ++axis) {
                std::cout << ' ' << static_cast<float>(point.position[axis] - relative_camera[axis]);
            }
        }
        std::cout << ' ' << state.speed << ' ' << state.bow_strength;
        print(replay.origin);
        print(relative_camera);
        std::cout << ' ' << draw.ray.has_value();
        if (draw.ray) {
            print((*draw.ray)[0]);
            print((*draw.ray)[1]);
        }
        std::cout << ' ' << draw.entity << ' ' << draw.fraction;
        print(path.hit && path.hit->block ? path.hit->position : trajectory_missing_hit);
        print(path.hit && path.hit->entity_position ? *path.hit->entity_position : trajectory_missing_hit);
        std::cout << ' ' << renders_block << ' ' << renders_entity;
        if (renders_block || renders_entity) {
            auto center = renders_block ? replay.hit->position : *replay.hit->entity_position;
            for (std::size_t axis = 0; axis < center.size(); ++axis) {
                center[axis] -= relative_camera[axis];
            }
            print(center);
        }
        if (path.hit && path.hit->entity_bounds) {
            print(path.hit->entity_bounds->minimum);
            print(path.hit->entity_bounds->maximum);
        }
        std::cout << '\n';
    }
    return true;
}

}

int main() {
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    int marker;
    while (std::cin >> marker) {
        if (!replay_case(marker)) {
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}
