#include "block_in_targets.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace opendrip {
namespace {

constexpr Module39Cell missing_cell{-1, -1, -1};
constexpr double high = 0.9;
constexpr double low = 1.0 - high;
constexpr double radians_to_degrees = 180.0;
constexpr double pi = 3.141592653589793;
constexpr std::array<Module39Cell, 4> horizontal_neighbors{{
    {1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1},
}};

int32_t add_coordinate(int32_t coordinate, int32_t offset) noexcept {
    return static_cast<int32_t>(static_cast<uint32_t>(coordinate) + static_cast<uint32_t>(offset));
}

int32_t relative_coordinate(int32_t coordinate, int32_t origin) noexcept {
    return static_cast<int32_t>(static_cast<uint32_t>(coordinate) - static_cast<uint32_t>(origin));
}

Module39Cell offset_cell(const Module39Cell& cell, const Module39Cell& offset) noexcept {
    return {add_coordinate(cell[0], offset[0]), add_coordinate(cell[1], offset[1]),
            add_coordinate(cell[2], offset[2])};
}

int32_t truncate32(double value) noexcept {
    constexpr auto limit = std::numeric_limits<int32_t>::min();
    return value >= limit && value < -static_cast<double>(limit) ? static_cast<int32_t>(value) : limit;
}

float wrap_yaw(float yaw) noexcept {
    yaw = std::fmod(yaw, 360.0f);
    if (yaw >= 180.0f) {
        yaw -= 360.0f;
    }
    if (yaw < -180.0f) {
        yaw += 360.0f;
    }
    return yaw;
}

int32_t quadrant(float yaw) noexcept {
    return truncate32(std::floor((yaw + 180.0f) / 90.0f)) % 4;
}

std::optional<Module39Cell> nearest_bed(Module39Cell center, const Module39BlockQueries& world) {
    std::optional<Module39Cell> nearest;
    double closest = std::numeric_limits<float>::max();
    for (int32_t x = -5; x <= 5; ++x) {
        for (int32_t z = -5; z <= 5; ++z) {
            if (x != 0 && z != 0) {
                continue;
            }
            for (int32_t y = -3; y < 3; ++y) {
                const auto cell = offset_cell(center, {x, y, z});
                const double dx = static_cast<double>(cell[0]) - center[0];
                const double dy = static_cast<double>(cell[1]) - center[1];
                const double dz = static_cast<double>(cell[2]) - center[2];
                const double distance = dx * dx + dy * dy + dz * dz;
                if (world.is_bed(world.context, cell) && distance < closest) {
                    nearest = cell;
                    closest = distance;
                }
            }
        }
    }
    return nearest;
}

TrajectoryPosition up_face_point(int32_t x, int32_t z, int32_t sector, bool finishing) noexcept {
    if (x == 0) {
        return {high, 1.0, z < 0 ? low : high};
    }
    if (z == 0) {
        return {x > 0 ? high : low, 1.0, high};
    }
    if ((sector & 1) == 0) {
        if (x > 0) {
            return {high, 1.0, high};
        }
        return {low, 1.0, (z < 0) == finishing ? high : low};
    }
    return {x < 0 ? high : low, 1.0, z > 0 ? high : low};
}

TrajectoryPosition face_point(const Module39Cell& position, const Module39Cell& origin,
                              int32_t face, int32_t sector) noexcept {
    const int32_t x = relative_coordinate(position[0], origin[0]);
    const int32_t y = relative_coordinate(position[1], origin[1]);
    const int32_t z = relative_coordinate(position[2], origin[2]);
    switch (face) {
    case 0: return {x > 0 ? high : low, 0, z > 0 ? high : low};
    case 1: return up_face_point(x, z, sector, false);
    case 2: return {x < 0 ? high : low, y > 0 ? high : low, 0};
    case 3: return {x < 0 ? high : low, y > 0 ? high : low, 1.0};
    case 4: return {0, y > 0 ? high : low, z > 0 ? high : low};
    case 5: return {1.0, y > 0 ? high : low, z > 0 ? high : low};
    }
    return {};
}

int32_t face_toward(const Module39Cell& cell, const Module39Cell& parent) noexcept {
    if (cell[0] != parent[0]) {
        return cell[0] > parent[0] ? 4 : 5;
    }
    if (cell[2] != parent[2]) {
        return cell[2] > parent[2] ? 2 : 3;
    }
    return cell[1] <= parent[1] ? 1 : 0;
}

double squared_distance(const TrajectoryPosition& a, const TrajectoryPosition& b) noexcept {
    const double x = a[0] - b[0];
    const double y = a[1] - b[1];
    const double z = a[2] - b[2];
    return (y * y + x * x) + z * z;
}

} // namespace

bool module39_empty_block(bool modern, uint64_t block_key) noexcept {
    return modern ? block_key == 0x5f0e1ebb33324a17ull || block_key == 0xc25d1cdb18a7beeeull : block_key == 0;
}

bool module39_bed_block(bool modern, uint64_t block_key) noexcept {
    constexpr std::array<uint64_t, 16> beds{
        0xcbe2f75141b3af1aull, 0xb3f395886855a62bull, 0xa670ac3b9bf65d1cull, 0xd8f7547fd3e85248ull,
        0x5dfd154c07e55541ull, 0x74204c971ed93378ull, 0x08bc1fdca8f1026dull, 0x72f8ae00e2ba2046ull,
        0xda942d278dcdefb7ull, 0xe46eb0f9424a0da6ull, 0xfc9eb2b8a1050427ull, 0x9bc6283a2047e90dull,
        0x54a9bf93a6c55237ull, 0x6e4ed330c55ce478ull, 0x4e0e061faabce3d8ull, 0x7f1e250d6a18b950ull,
    };
    return modern ? std::find(beds.begin(), beds.end(), block_key) != beds.end() : block_key == 26;
}

int module39_target_obstruction(const Module39Target& target,
                                const std::vector<Module39ActorBounds>& actors) noexcept {
    TrajectoryPosition point{target.cell[0] + 0.5, target.cell[1] + 0.5, target.cell[2] + 0.5};
    constexpr std::array<TrajectoryPosition, 6> shifts{{
        {0, -0.5, 0}, {0, 0.5, 0}, {0, 0, -0.5}, {0, 0, 0.5}, {-0.5, 0, 0}, {0.5, 0, 0},
    }};
    if (target.face >= 0 && target.face < static_cast<int32_t>(shifts.size())) {
        const auto& shift = shifts[static_cast<size_t>(target.face)];
        for (size_t axis = 0; axis < point.size(); ++axis) {
            point[axis] += shift[axis];
        }
    }
    for (const auto& actor : actors) {
        const auto& bounds = actor.bounds;
        if (point[0] >= bounds.minimum[0] && point[0] <= bounds.maximum[0] &&
            point[1] >= bounds.minimum[1] && point[1] <= bounds.maximum[1] &&
            point[2] >= bounds.minimum[2] && point[2] <= bounds.maximum[2]) {
            return actor.related_to_player ? 2 : 1;
        }
    }
    return 0;
}

int32_t module39_use_delay(int32_t setting, double sample) noexcept {
    if (setting <= 0) {
        return 0;
    }
    const auto delay = truncate32(sample + sample + static_cast<double>(setting));
    return std::min(std::max(delay, setting), add_coordinate(setting, 2));
}

void Module39Targets::start(const TrajectoryPosition& player, Module39Angles view, bool orient_to_bed,
                            const Module39BlockQueries& world, int32_t initial_aim_delay,
                            int32_t initial_post_use_delay) {
    const bool post_use_pending = post_use_pending_;
    *this = {};
    post_use_pending_ = post_use_pending;
    aim_delay_ = initial_aim_delay;
    post_use_delay_ = initial_post_use_delay;
    center_ = {truncate32(std::floor(player[0])), truncate32(std::floor(player[1])),
               truncate32(std::floor(player[2]))};
    restore_angles_ = {wrap_yaw(view.yaw), view.pitch};
    angle_quadrant_ = quadrant(restore_angles_.yaw);
    if (!orient_to_bed) {
        return;
    }

    constexpr std::array<Module39Cell, 9> shifts{{
        {}, {0, 0, 1}, {0, 0, 2}, {1, 0, 0}, {2, 0, 0},
        {0, 0, -1}, {0, 0, -2}, {-1, 0, 0}, {-2, 0, 0},
    }};
    for (const auto& shift : shifts) {
        const auto candidate = offset_cell(center_, shift);
        if (shift != Module39Cell{} && !world.is_air(world.context, candidate)) {
            continue;
        }
        const auto bed = nearest_bed(candidate, world);
        if (!bed || *bed == missing_cell) {
            continue;
        }
        const double x = static_cast<double>((*bed)[0]) + 0.5 - candidate[0];
        const double y = static_cast<double>((*bed)[1]) - candidate[1];
        const double z = static_cast<double>((*bed)[2]) + 0.5 - candidate[2];
        const float yaw = static_cast<float>(std::atan2(z, x) * radians_to_degrees / pi) - 90.0f;
        const float pitch = static_cast<float>(std::atan2(y, std::sqrt(x * x + z * z)) * -radians_to_degrees / pi);
        restore_angles_ = {wrap_yaw(yaw), pitch};
        angle_quadrant_ = quadrant(restore_angles_.yaw);
        oriented_to_bed_ = true;
        center_ = candidate;
        break;
    }
}

void Module39Targets::plan_working(const Module39BlockQueries& world) {
    const auto above = offset_cell(center_, {0, 2, 0});
    if (!world.is_air(world.context, above)) {
        return;
    }
    const Module39Cell origin{truncate32(static_cast<float>(center_[0])),
                             truncate32(static_cast<float>(center_[1])),
                             truncate32(static_cast<float>(center_[2]))};
    constexpr size_t width = 11;
    constexpr size_t first = (width * width) / 2;
    const auto seed = offset_cell(origin, {0, 2, 0});
    struct PathCell {
        Module39Cell cell;
        size_t predecessor;
    };
    std::array<bool, width * width> visited{};
    std::vector<PathCell> path{{seed, 0}};
    visited[first] = true;
    for (size_t index = 0; index < path.size(); ++index) {
        const auto node = path[index];
        if (!world.is_air(world.context, node.cell)) {
            for (size_t current = index; current != 0; current = path[current].predecessor) {
                const auto& edge = path[current];
                const auto face = face_toward(edge.cell, path[edge.predecessor].cell);
                queue_.push_back({edge.cell, face, face_point(edge.cell, origin, face, angle_quadrant_)});
            }
            return;
        }
        for (const auto& shift : horizontal_neighbors) {
            const auto cell = offset_cell(node.cell, shift);
            const int32_t x = relative_coordinate(cell[0], seed[0]);
            const int32_t z = relative_coordinate(cell[2], seed[2]);
            if (x * x + z * z > 24) {
                continue;
            }
            const auto slot = static_cast<size_t>(x + 5) * width + static_cast<size_t>(z + 5);
            if (!visited[slot]) {
                visited[slot] = true;
                path.push_back({cell, index});
            }
        }
    }
}

void Module39Targets::plan_finishing(const Module39BlockQueries& world) {
    if (static_cast<uint32_t>(angle_quadrant_) >= 4) {
        return;
    }
    constexpr std::array<Module39Cell, 7> bed_offsets{{
        {1, 0, 2}, {1, 0, 1}, {-1, 0, 2}, {-1, 0, 1}, {-1, 0, 0}, {0, 0, -1}, {1, 0, 0},
    }};
    constexpr std::array<Module39Cell, 4> ordinary_offsets{{
        {0, 0, 1}, {1, 0, 0}, {-1, 0, 0}, {0, 0, -1},
    }};
    const auto append_column = [&](Module39Cell offset) {
        const auto x = offset[0];
        const auto z = offset[2];
        switch (angle_quadrant_) {
        case 0: offset = {-x, 0, -z}; break;
        case 1: offset = {z, 0, -x}; break;
        case 3: offset = {-z, 0, x}; break;
        }
        const auto point = up_face_point(offset[0], offset[2], angle_quadrant_, true);
        for (int32_t y = -2; y <= 1; ++y) {
            offset[1] = y;
            const auto above = offset_cell(center_, offset);
            if (world.is_air(world.context, above)) {
                queue_.push_back({offset_cell(above, {0, -1, 0}), 1, point});
            }
        }
    };
    if (oriented_to_bed_ && planned_working_) {
        for (const auto& offset : bed_offsets) {
            append_column(offset);
        }
    } else {
        for (const auto& offset : ordinary_offsets) {
            append_column(offset);
        }
    }
}

bool Module39Targets::select(bool finishing, const Module39BlockQueries& world) {
    if (!queue_.empty()) {
        return true;
    }
    if (finishing) {
        plan_finishing(world);
    } else {
        plan_working(world);
    }
    if (queue_.empty() || queue_.front().cell == missing_cell) {
        planned_working_ = false;
        clear_current();
        return false;
    }
    current_ = queue_.front();
    if (!finishing) {
        planned_working_ = true;
    }
    return true;
}

bool Module39Targets::discard() noexcept {
    if (!queue_.empty()) {
        queue_.pop_front();
    }
    if (queue_.empty()) {
        clear_current();
        return false;
    }
    if (queue_.front().cell == missing_cell) {
        clear_current();
    } else {
        current_ = queue_.front();
    }
    return true;
}

void Module39Targets::clear_current() noexcept {
    current_.reset();
}

Module39TargetStep Module39Targets::phase_one(const Module39PhaseOneQueries& queries,
                                              const TrajectoryPosition& player, bool modern,
                                              bool* obstruction_skipped) {
    if (obstruction_skipped) {
        *obstruction_skipped = false;
    }
    if (!current_) {
        aim_ticks_ = 0;
        return Module39TargetStep::wait;
    }
    if (post_use_pending_) {
        post_use_ticks_ = add_coordinate(post_use_ticks_, 1);
        if (post_use_ticks_ >= post_use_delay_) {
            post_use_pending_ = false;
            post_use_ticks_ = 0;
            if (!discard()) {
                return Module39TargetStep::advance;
            }
        }
    }

    // After a timed pop the raw entry is processed in this tick, including the sentinel cell.
    const auto& target = queue_.front();
    const auto skip_obstructed_target = [&] {
        if (obstruction_skipped) {
            *obstruction_skipped = true;
        }
        return discard() ? Module39TargetStep::wait : Module39TargetStep::advance;
    };
    const auto hit = queries.crosshair(queries.context);
    if (hit.kind == Module39HitKind::entity) {
        const auto ray = queries.block_ray(queries.context, 4.5);
        if (ray != target.cell) {
            return Module39TargetStep::wait;
        }
        const auto point = queries.block_ray_point(queries.context);
        const auto eye = point ? queries.eye_position(queries.context) : std::nullopt;
        if (eye) {
            const double measured = std::sqrt(squared_distance(*point, *eye));
            const float eye_distance = static_cast<float>(measured);
            const float limit = modern ? eye_distance : eye_distance * eye_distance;
            const auto entity_point = queries.crosshair_point(queries.context);
            if (entity_point && limit >= static_cast<float>(squared_distance(*entity_point, player))) {
                return skip_obstructed_target();
            }
        }
        return Module39TargetStep::wait;
    }
    if (hit.kind == Module39HitKind::missing || (hit.kind == Module39HitKind::block &&
        (hit.cell != target.cell || queries.crosshair_face(queries.context) != target.face))) {
        aim_ticks_ = 0;
        return Module39TargetStep::wait;
    }
    if (hit.kind != Module39HitKind::block ||
        std::find(used_cells_.begin(), used_cells_.end(), target.cell) != used_cells_.end()) {
        return Module39TargetStep::wait;
    }

    const int32_t ticks = aim_ticks_;
    aim_ticks_ = add_coordinate(ticks, 1);
    if (ticks < aim_delay_) {
        return Module39TargetStep::wait;
    }
    const int blocked = queries.obstruction(queries.context, target);
    if (blocked == 0) {
        return Module39TargetStep::use;
    }
    if (blocked == 1) {
        return skip_obstructed_target();
    }
    return Module39TargetStep::wait;
}

bool Module39Targets::finish_use(int32_t next_aim_delay, int32_t next_post_use_delay) {
    if (queue_.empty()) {
        return false;
    }
    aim_ticks_ = 0;
    post_use_ticks_ = 0;
    used_cells_.push_back(queue_.front().cell);
    aim_delay_ = next_aim_delay;
    post_use_delay_ = next_post_use_delay;
    post_use_pending_ = post_use_delay_ > 0;
    return post_use_pending_ || discard();
}

} // namespace opendrip
