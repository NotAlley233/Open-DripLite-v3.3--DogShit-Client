#include "reach_hit.hpp"

#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace opendrip {
namespace {

int32_t signed_bits(uint32_t value) {
    int32_t result;
    std::memcpy(&result, &value, sizeof result);
    return result;
}

std::optional<std::size_t> nearest_combo_target(const ReachHitFrame& frame,
                                                const std::vector<ReachHitTarget>& targets) {
    constexpr double pi = 3.141592653589793;
    constexpr double limit = 8.0 * 8.0;
    double nearest = (std::numeric_limits<float>::max)();
    std::optional<std::size_t> selected;
    for (std::size_t index = 0; index < targets.size(); ++index) {
        const auto& target = targets[index];
        if (!target.combo_alive) {
            continue;
        }
        const double dx = target.position[0] - frame.position[0];
        const double dy = frame.position[1] - target.position[1];
        const double dz = target.position[2] - frame.position[2];
        const float yaw = static_cast<float>(std::atan2(dz, dx) * 180.0 / pi - 90.0);
        float delta = std::fmod(frame.yaw - yaw, 360.0f);
        if (delta >= 180.0f) {
            delta -= 360.0f;
        } else if (delta < -180.0f) {
            delta += 360.0f;
        }
        const double distance = (dy * dy + dx * dx) + dz * dz;
        // Mode 2 keeps the first closest player. The yaw cut uses the signed wrapped angle.
        if (delta > 45.0f || distance > limit || !(distance < nearest)) {
            continue;
        }
        selected = index;
        nearest = distance;
    }
    return selected;
}

void order_box_axis(double& minimum, double& maximum) {
    // Both Java box constructors normalize their limits with Math.min and Math.max.
    if (std::isnan(minimum)) {
        maximum = minimum;
    } else if (std::isnan(maximum)) {
        minimum = maximum;
    } else if (minimum > maximum || (minimum == 0.0 && maximum == 0.0 && std::signbit(maximum))) {
        std::swap(minimum, maximum);
    }
}

ReachHitBox translate_box(ReachHitBox box, const ReachHitPoint& position, const ReachHitPoint& historical) {
    const double dx = historical[0] - position[0];
    const double dy = historical[1] - position[1];
    const double dz = historical[2] - position[2];
    if ((dx * dx + dy * dy) + dz * dz == 0.0) {
        return box;
    }
    const ReachHitPoint delta{dx, dy, dz};
    for (std::size_t axis = 0; axis < delta.size(); ++axis) {
        box.minimum[axis] += delta[axis];
        box.maximum[axis] += delta[axis];
        order_box_axis(box.minimum[axis], box.maximum[axis]);
    }
    return box;
}

ReachHitBox expand_box(ReachHitBox box, double margin) {
    for (std::size_t axis = 0; axis < box.minimum.size(); ++axis) {
        box.minimum[axis] -= margin;
        box.maximum[axis] += margin;
        order_box_axis(box.minimum[axis], box.maximum[axis]);
    }
    return box;
}

bool contains_eye(const ReachHitBox& box, const ReachHitPoint& eye, bool modern) {
    for (std::size_t axis = 0; axis < eye.size(); ++axis) {
        const bool above_minimum = modern ? eye[axis] >= box.minimum[axis] : eye[axis] > box.minimum[axis];
        if (!above_minimum || !(eye[axis] < box.maximum[axis])) {
            return false;
        }
    }
    return true;
}

double point_distance(const ReachHitPoint& first, const ReachHitPoint& second, bool modern) {
    const double dx = second[0] - first[0];
    const double dy = second[1] - first[1];
    const double dz = second[2] - first[2];
    const double distance = std::sqrt((dx * dx + dy * dy) + dz * dz);
    return modern ? distance : static_cast<float>(distance);
}

ReachHitPoint clamp_to_box(ReachHitPoint point, const ReachHitBox& box) {
    for (std::size_t axis = 0; axis < point.size(); ++axis) {
        // The second operand wins ties and unordered comparisons in MAXSD and MINSD.
        const double lower = box.minimum[axis] > point[axis] ? box.minimum[axis] : point[axis];
        point[axis] = box.maximum[axis] < lower ? box.maximum[axis] : lower;
    }
    return point;
}

}

bool ReachHitState::allow_combo(const ReachHitFrame& frame, const std::vector<ReachHitTarget>& targets,
                                const ReachHitPolicy& policy) {
    if (frame.hurt_time >= 9) {
        count_ = 0;
        return !policy.combo_only;
    }
    const auto selected = nearest_combo_target(frame, targets);
    if (!selected) {
        target_hurt_ = 0;
        target_id_ = -1;
        count_ = 0;
        return !policy.combo_only;
    }
    const auto& target = targets[*selected];
    const int32_t since_attack = signed_bits(static_cast<uint32_t>(frame.age) -
                                             static_cast<uint32_t>(frame.last_attack_age));
    if (target_id_ == -1 || target.id != target_id_ || since_attack >= 101) {
        target_id_ = target.id;
        count_ = 0;
        return !policy.combo_only;
    }
    if (target.hurt_time > target_hurt_) {
        count_ = signed_bits(static_cast<uint32_t>(count_) + 1u);
    }
    target_hurt_ = target.hurt_time;
    return (!policy.combo_only || count_ > 0) && (policy.combo_limit == 0 || count_ < policy.combo_limit);
}

float reach_hit_range(float sampled, bool sprint_only, bool sprinting) {
    return sprint_only && !sprinting ? 3.0f : sampled;
}

std::optional<ReachHitSelection> select_reach_hit(
    const ReachHitFrame& frame, const std::vector<ReachHitTarget>& targets, const ReachHitPolicy& policy,
    float effective_range, const ReachHistory* history,
    const std::function<std::optional<ReachHitPoint>(const ReachHitBox&, const ReachHitPoint&,
                                                    const ReachHitPoint&)>& intersect) {
    if (!intersect || (!(effective_range > 3.0f) && !history)) {
        return std::nullopt;
    }
    ReachHitPoint end;
    for (std::size_t axis = 0; axis < end.size(); ++axis) {
        end[axis] = frame.eye[axis] + static_cast<float>(frame.look[axis] * static_cast<double>(effective_range));
    }
    float margin = policy.expand_bounds ? policy.bounds_expansion : 0.0f;
    if (!policy.modern) {
        margin += 0.1f;
    }

    // The modern branch squares the initial limit while both versions measure linear distance.
    float nearest = policy.modern ? effective_range * effective_range : effective_range;
    std::optional<ReachHitSelection> selected;
    const auto consider_box = [&](std::size_t index, const ReachHitBox& box) {
        const auto expanded = expand_box(box, margin);
        const auto intersection = intersect(expanded, frame.eye, end);
        if (contains_eye(expanded, frame.eye, policy.modern)) {
            if (nearest >= 0.0f) {
                nearest = 0.0f;
                selected = ReachHitSelection{index, intersection.value_or(frame.eye)};
                return true;
            }
            return false;
        }
        if (intersection) {
            const double distance = point_distance(frame.eye, *intersection, policy.modern);
            if (nearest == 0.0f || nearest > distance) {
                nearest = static_cast<float>(distance);
                selected = ReachHitSelection{index, *intersection};
                return true;
            }
        }
        return false;
    };
    const auto excluded_y = [&](double y) {
        return policy.exclude_eye_level && std::abs(frame.position[1] - (y + 1.62f)) < 0.2f;
    };
    const auto consider_target = [&](std::size_t index) {
        const auto& target = targets[index];
        if (!target.bounds || excluded_y(target.position[1]) || consider_box(index, *target.bounds) || !history) {
            return;
        }
        if (const auto* positions = history->find(target.id)) {
            for (const auto& historical : *positions) {
                if (!excluded_y(historical[1])) {
                    consider_box(index, translate_box(*target.bounds, target.position, historical));
                }
            }
        }
    };

    if (policy.combo_only) {
        if (const auto candidate = nearest_combo_target(frame, targets)) {
            consider_target(*candidate);
        }
    } else {
        for (std::size_t index = 0; index < targets.size(); ++index) {
            consider_target(index);
        }
    }
    // UCOMISS/JB accepts a strict win or an unordered comparison against the obstacle.
    if (!selected || targets[selected->index].hurt_time > 3 ||
        (frame.obstacle_distance && nearest >= static_cast<float>(*frame.obstacle_distance))) {
        return std::nullopt;
    }
    selected->point = clamp_to_box(selected->point, *targets[selected->index].bounds);
    return selected;
}

}
