#pragma once

#include "reach_history.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace opendrip {

using ReachHitPoint = ReachHistoryPoint;

struct ReachHitBox {
    ReachHitPoint minimum;
    ReachHitPoint maximum;
};

struct ReachHitTarget {
    int32_t id;
    ReachHitPoint position;
    int32_t hurt_time;
    bool combo_alive;
    std::optional<ReachHitBox> bounds;
};

struct ReachHitFrame {
    ReachHitPoint position;
    ReachHitPoint eye;
    ReachHitPoint look;
    float yaw;
    int32_t hurt_time;
    int32_t age;
    int32_t last_attack_age;
    bool sprinting;
    std::optional<double> obstacle_distance;
};

struct ReachHitPolicy {
    bool modern;
    bool sprint_only;
    bool combo_only;
    bool expand_bounds;
    bool exclude_eye_level;
    int32_t combo_limit;
    float bounds_expansion;
};

struct ReachHitSelection {
    std::size_t index;
    ReachHitPoint point;
};

class ReachHitState {
public:
    bool allow_combo(const ReachHitFrame& frame, const std::vector<ReachHitTarget>& targets,
                     const ReachHitPolicy& policy);

private:
    int32_t target_hurt_ = 0;
    int32_t target_id_ = -1;
    int32_t count_ = 0;
};

float reach_hit_range(float sampled, bool sprint_only, bool sprinting);

// Targets retain host order and exclude the local player. A non-null history enables history use.
// The callback clips against the supplied translated and expanded box.
std::optional<ReachHitSelection> select_reach_hit(
    const ReachHitFrame& frame, const std::vector<ReachHitTarget>& targets, const ReachHitPolicy& policy,
    float effective_range, const ReachHistory* history,
    const std::function<std::optional<ReachHitPoint>(const ReachHitBox&, const ReachHitPoint&,
                                                    const ReachHitPoint&)>& intersect);

}
