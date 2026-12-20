#pragma once

#include "../visual/trajectories.hpp"

#include <deque>

namespace opendrip {

using Module39Cell = std::array<int32_t, 3>;

struct Module39BlockQueries {
    void* context;
    bool (*is_air)(void*, Module39Cell);
    bool (*is_bed)(void*, Module39Cell);
};

struct Module39Target {
    Module39Cell cell;
    int32_t face;
    TrajectoryPosition local_hit;
};

struct Module39Angles {
    float yaw;
    float pitch;
};

enum class Module39HitKind { missing = -1, miss = 0, block = 1, entity = 2 };

struct Module39Crosshair {
    Module39HitKind kind;
    Module39Cell cell;
};

struct Module39ActorBounds {
    TrajectoryBounds bounds;
    bool related_to_player;
};

struct Module39PhaseOneQueries {
    void* context;
    Module39Crosshair (*crosshair)(void*);
    std::optional<int32_t> (*crosshair_face)(void*);
    std::optional<TrajectoryPosition> (*crosshair_point)(void*);
    std::optional<Module39Cell> (*block_ray)(void*, double distance);
    std::optional<TrajectoryPosition> (*block_ray_point)(void*);
    std::optional<TrajectoryPosition> (*eye_position)(void*);
    int (*obstruction)(void*, const Module39Target&);
};

enum class Module39TargetStep { wait, use, advance };

bool module39_empty_block(bool modern, uint64_t block_key) noexcept;
bool module39_bed_block(bool modern, uint64_t block_key) noexcept;
int module39_target_obstruction(const Module39Target& target,
                                const std::vector<Module39ActorBounds>& actors) noexcept;
int32_t module39_use_delay(int32_t setting, double sample) noexcept;

class Module39Targets {
public:
    void start(const TrajectoryPosition& player, Module39Angles view, bool orient_to_bed,
               const Module39BlockQueries& world, int32_t initial_aim_delay = 0,
               int32_t initial_post_use_delay = 0);
    // Select the first target for state 2 or state 4. False exhausts the stage.
    bool select(bool finishing, const Module39BlockQueries& world);
    bool discard() noexcept;
    void clear_current() noexcept;
    Module39TargetStep phase_one(const Module39PhaseOneQueries& queries, const TrajectoryPosition& player,
                                 bool modern, bool* obstruction_skipped = nullptr);
    // Call after phase_one returns use and the host issues it. False exhausts the stage.
    bool finish_use(int32_t next_aim_delay, int32_t next_post_use_delay);
    void set_aim_delay(int32_t delay) noexcept { aim_delay_ = delay; }

    Module39Cell center() const noexcept { return center_; }
    const std::optional<Module39Target>& current() const noexcept { return current_; }
    Module39Angles restore_angles() const noexcept { return restore_angles_; }
    bool post_use_pending() const noexcept { return post_use_pending_; }

private:
    void plan_working(const Module39BlockQueries& world);
    void plan_finishing(const Module39BlockQueries& world);

    Module39Cell center_{};
    std::optional<Module39Target> current_;
    std::deque<Module39Target> queue_;
    std::vector<Module39Cell> used_cells_;
    Module39Angles restore_angles_{};
    int32_t angle_quadrant_ = 0;
    int32_t aim_delay_ = 0;
    int32_t aim_ticks_ = 0;
    int32_t post_use_delay_ = 0;
    int32_t post_use_ticks_ = 0;
    bool post_use_pending_ = false;
    bool oriented_to_bed_ = false;
    bool planned_working_ = false;
};

}
