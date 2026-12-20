#include "bed_plates.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace opendrip {
namespace {

constexpr std::int32_t bed_id = 26;
constexpr std::uint32_t fallback_material_category = 7;
constexpr std::int32_t scan_radius = 24;
constexpr std::int32_t scan_width = 2 * scan_radius + 1;
constexpr std::int32_t scan_chunks = scan_width * scan_width;
constexpr std::int32_t min_block = std::numeric_limits<std::int32_t>::min();
constexpr std::int32_t max_block = std::numeric_limits<std::int32_t>::max();

std::int32_t chunk_coordinate(double coordinate) {
    const double block = std::floor(coordinate);
    if (block < min_block || block > max_block) {
        return min_block / 16;
    }
    return static_cast<std::int32_t>(std::floor(block / 16));
}

bool nearby(const BedBlockPos& first, const BedBlockPos& second) {
    const auto x = static_cast<float>(first[0]) - static_cast<float>(second[0]);
    const auto y = static_cast<float>(first[1]) - static_cast<float>(second[1]);
    const auto z = static_cast<float>(first[2]) - static_cast<float>(second[2]);
    return x * x + y * y + z * z < 2.0f;
}

std::optional<BedBlockPos> offset_position(const BedBlockPos& base, const BedBlockPos& offset) {
    BedBlockPos result{};
    for (std::size_t axis = 0; axis < result.size(); ++axis) {
        const auto sum = static_cast<std::int64_t>(base[axis]) + offset[axis];
        if (sum < min_block || sum > max_block) {
            return std::nullopt;
        }
        result[axis] = static_cast<std::int32_t>(sum);
    }
    return result;
}

std::optional<BedMaterial> material(std::int32_t id, std::optional<std::uint32_t> fallback_argb) {
    switch (id) {
    case 35: return BedMaterial{1, 0xffffffff};
    case 121: return BedMaterial{3, 0xffffffff};
    case 65: return BedMaterial{4, 0xffffffff};
    case 20:
    case 95: return BedMaterial{5, 0xffffffff};
    case 49: return BedMaterial{6, 0xffffffff};
    default:
        if (fallback_argb) {
            return BedMaterial{fallback_material_category, *fallback_argb | 0xff000000};
        }
        return std::nullopt;
    }
}

std::optional<BedLabel> build_label(const BedBlockPos& base, const BedLabelWorld& world) {
    BedLabel label{{static_cast<double>(base[0]), static_cast<double>(base[1]),
                    static_cast<double>(base[2])}, {}};
    std::array<bool, 8> categories{};
    bool paired = false;

    for (std::int32_t radius = 1; radius <= 5; ++radius) {
        bool found_bed = false;
        bool found_material = false;
        for (std::int32_t x = -radius; x <= radius && !(found_bed && found_material); ++x) {
            for (std::int32_t y = 0; y <= radius - std::abs(x) && !(found_bed && found_material); ++y) {
                const std::int32_t remaining = radius - std::abs(x) - y;
                // The ordered shell keeps only abs(x) + y + abs(z) == radius.
                for (const auto z : {-remaining, remaining}) {
                    const BedBlockPos offset{x, y, z};
                    const auto position = offset_position(base, offset);
                    const auto read = categories[fallback_material_category] ? BedBlockRead::solidity
                                                                             : BedBlockRead::map_color;
                    const auto block = position ? world.block(world.context, *position, read) : std::nullopt;
                    if (block) {
                        const auto id = block->shell_classified_id.value_or(block->classified_id);
                        if (id == bed_id) {
                            paired = paired || radius == 1;
                            found_bed = true;
                            for (std::size_t axis = 0; axis < offset.size(); ++axis) {
                                label.position[axis] = base[axis] + offset[axis] * 0.5;
                            }
                        } else if (const auto item = material(id, block->fallback_argb);
                                   item && !categories[item->category]) {
                            categories[item->category] = true;
                            label.materials.push_back(*item);
                            found_material = true;
                        }
                    }
                    if (remaining == 0 || (found_bed && found_material)) {
                        break;
                    }
                }
            }
        }
    }
    if (!paired) {
        return std::nullopt;
    }
    std::reverse(label.materials.begin(), label.materials.end());
    return label;
}

std::optional<std::array<double, 3>> read_player_position(const BedLabelWorld& world, BedLabelPositionRead read) {
    const auto position = world.player_position(world.context, read);
    if (!position || !std::all_of(position->begin(), position->end(), [](double value) { return std::isfinite(value); })) {
        return std::nullopt;
    }
    return position;
}

double player_distance_squared(const BedLabel& label, const std::array<double, 3>& player) {
    const double x = label.position[0] - player[0];
    const double y = label.position[1] - player[1];
    const double z = label.position[2] - player[2];
    return (y * y + x * x) + z * z;
}

using LabelIterator = std::vector<BedLabel>::iterator;

struct FartherFirst {
    const std::array<double, 3>& player;

    bool operator()(const BedLabel& a, const BedLabel& b) const {
        return player_distance_squared(a, player) > player_distance_squared(b, player);
    }
};

void order_three(LabelIterator a, LabelIterator b, LabelIterator c, FartherFirst before) {
    if (before(*b, *a)) {
        std::iter_swap(a, b);
    }
    if (before(*c, *b)) {
        std::iter_swap(b, c);
        if (before(*b, *a)) {
            std::iter_swap(a, b);
        }
    }
}

bool insert_labels(LabelIterator first, LabelIterator last, FartherFirst before, bool limited = false) {
    if (last - first < 2) {
        return true;
    }
    auto next = first + 1;
    if (limited && last - first >= 3) {
        order_three(first, first + 1, first + 2, before);
        next = first + 3;
    }
    unsigned moved = 0;
    for (; next != last; ++next) {
        if (!before(*next, *(next - 1))) {
            continue;
        }
        auto label = std::move(*next);
        auto position = next;
        do {
            *position = std::move(*(position - 1));
            --position;
        } while (position != first && before(label, *(position - 1)));
        *position = std::move(label);
        if (limited && ++moved == 8) {
            return next + 1 == last;
        }
    }
    return true;
}

std::pair<LabelIterator, bool> partition_labels(LabelIterator first, LabelIterator last,
                                                 FartherFirst before, bool equals_left) {
    const auto belongs_left = [&](const BedLabel& label) {
        return equals_left ? !before(*first, label) : before(label, *first);
    };
    auto left = first + 1;
    auto right = last;
    bool already_partitioned = true;
    for (;;) {
        while (left != right && belongs_left(*left)) {
            ++left;
        }
        while (left != right && !belongs_left(*(right - 1))) {
            --right;
        }
        if (left == right) {
            break;
        }
        std::iter_swap(left++, --right);
        already_partitioned = false;
    }
    const auto pivot = left - 1;
    if (pivot != first) {
        std::iter_swap(first, pivot);
    }
    return {pivot, already_partitioned};
}

std::ptrdiff_t nearer_child(LabelIterator first, std::ptrdiff_t parent, std::ptrdiff_t count, FartherFirst before) {
    const auto left = 2 * parent + 1;
    return left + 1 < count && before(first[left], first[left + 1]) ? left + 1 : left;
}

void order_with_heap(LabelIterator first, LabelIterator last, FartherFirst before) {
    auto count = last - first;
    for (auto start = count / 2; start > 0;) {
        auto parent = --start;
        auto child = nearer_child(first, parent, count, before);
        if (before(first[child], first[parent])) {
            continue;
        }
        auto label = std::move(first[parent]);
        do {
            first[parent] = std::move(first[child]);
            parent = child;
            if (parent >= count / 2) {
                break;
            }
            child = nearer_child(first, parent, count, before);
        } while (!before(first[child], label));
        first[parent] = std::move(label);
    }

    for (; count > 1; --count) {
        auto top = std::move(*first);
        std::ptrdiff_t hole = 0;
        while (hole < count / 2) {
            const auto child = nearer_child(first, hole, count, before);
            first[hole] = std::move(first[child]);
            hole = child;
        }
        if (hole != count - 1) {
            auto label = std::move(first[count - 1]);
            while (hole > 0) {
                const auto parent = (hole - 1) / 2;
                if (!before(first[parent], label)) {
                    break;
                }
                first[hole] = std::move(first[parent]);
                hole = parent;
            }
            first[hole] = std::move(label);
        }
        first[count - 1] = std::move(top);
    }
}

void order_labels(LabelIterator first, LabelIterator last, FartherFirst before, std::size_t depth, bool leftmost) {
    while (last - first >= 24) {
        if (depth == 0) {
            order_with_heap(first, last, before);
            return;
        }
        --depth;
        const auto middle = first + (last - first) / 2;
        if (last - first > 128) {
            order_three(first, middle, last - 1, before);
            order_three(first + 1, middle - 1, last - 2, before);
            order_three(first + 2, middle + 1, last - 3, before);
            order_three(middle - 1, middle, middle + 1, before);
            std::iter_swap(first, middle);
        } else {
            order_three(middle, first, last - 1, before);
        }
        const bool equals_left = !leftmost && !before(*(first - 1), *first);
        const auto [pivot, already_partitioned] = partition_labels(first, last, before, equals_left);
        if (!equals_left) {
            if (already_partitioned) {
                const bool left_done = insert_labels(first, pivot, before, true);
                const bool right_done = insert_labels(pivot + 1, last, before, true);
                if (right_done) {
                    if (left_done) {
                        return;
                    }
                    last = pivot;
                    continue;
                }
                if (left_done) {
                    first = pivot + 1;
                    continue;
                }
            }
            order_labels(first, pivot, before, depth, leftmost);
            leftmost = false;
        }
        first = pivot + 1;
    }
    insert_labels(first, last, before);
}

}

void order_bed_labels(std::vector<BedLabel>& labels, const std::array<double, 3>& player) {
    std::size_t depth = 0;
    for (auto length = labels.size(); length > 1; length /= 2) {
        depth += 2;
    }
    order_labels(labels.begin(), labels.end(), {player}, depth, true);
}

void BedLabels::tick(std::int32_t player_age, const BedLabelWorld& world) {
    if (!world.scan || !world.block || !world.player_position) {
        invalidate_frame();
        return;
    }
    if (player_age_ != -1 && player_age < player_age_) {
        invalidate_frame();
    }
    if (!labels_.empty() && !revalidate_one(world)) {
        invalidate_frame();
        return;
    }

    const auto player = read_player_position(world, BedLabelPositionRead::scan);
    if (!player) {
        invalidate_frame();
        return;
    }
    const std::int32_t origin_x = chunk_coordinate((*player)[0]) - scan_radius;
    const std::int32_t origin_z = chunk_coordinate((*player)[2]) - scan_radius;
    const auto above_zero = std::max(0, std::min(13, chunk_coordinate((*player)[1])) + 2);
    const auto minimum_y = world.minimum_y ? world.minimum_y(world.context) : std::optional<std::int32_t>{0};
    if (!minimum_y) {
        invalidate_frame();
        return;
    }
    player_age_ = player_age;
    const auto below_zero = static_cast<std::int32_t>(std::abs(static_cast<std::int64_t>(*minimum_y)) / 16);
    const auto sections = above_zero + below_zero;
    const std::int32_t budget = labels_.empty() ? 76 : 601;
    const std::int32_t quotient = scan_chunks / budget;
    const std::int32_t remainder = scan_chunks % budget;
    // The original applies the remainder to the start only after the shorter batches begin.
    const auto start = quotient * scan_cursor_ + (scan_cursor_ >= remainder ? remainder : 0);
    const auto count = quotient + (scan_cursor_ < remainder);

    std::vector<BedBlockPos> discovered;
    for (auto index = start; index < start + count; ++index) {
        if (!world.scan(world.context, origin_x + index % scan_width,
                        origin_z + index / scan_width, sections, *minimum_y, discovered)) {
            clear();
            return;
        }
        for (const auto& position : discovered) {
            const bool duplicate = std::any_of(candidates_.begin(), candidates_.end(),
                [&position](const BedBlockPos& candidate) { return nearby(position, candidate); });
            if (!duplicate) {
                candidates_.push_back(position);
            }
        }
        discovered.clear();
    }

    if (++scan_cursor_ >= budget) {
        scan_cursor_ = 0;
        for (const auto& candidate : candidates_) {
            revalidate(candidate, world, labels_, false);
        }
    }
}

bool BedLabels::revalidate_one(const BedLabelWorld& world) {
    if (refresh_cursor_ >= candidates_.size()) {
        const auto player = read_player_position(world, BedLabelPositionRead::publication);
        if (!player) {
            return false;
        }
        labels_.swap(staged_labels_);
        staged_labels_.clear();
        order_bed_labels(labels_, *player);
        if (!candidates_.empty()) {
            retired_first_candidate_ = candidates_.front();
        }
        candidates_.erase(std::remove_if(candidates_.begin(), candidates_.end(), [this](const BedBlockPos& candidate) {
            return std::find(retired_candidates_.begin(), retired_candidates_.end(), candidate) !=
                retired_candidates_.end();
        }), candidates_.end());
        retired_candidates_.clear();
        refresh_cursor_ = 0;
    }
    if (refresh_cursor_ < candidates_.size()) {
        revalidate(candidates_[refresh_cursor_++], world, staged_labels_, true);
    } else if (retired_first_candidate_) {
        // The original reads the retained first slot even after erasing the last candidate.
        ++refresh_cursor_;
        revalidate(*retired_first_candidate_, world, staged_labels_, true);
    }
    return true;
}

void BedLabels::revalidate(const BedBlockPos& candidate, const BedLabelWorld& world,
                           std::vector<BedLabel>& output, bool build_retired) {
    const auto block = world.block(world.context, candidate, BedBlockRead::classification);
    if (!block || block->classified_id != bed_id) {
        if (std::find(retired_candidates_.begin(), retired_candidates_.end(), candidate) == retired_candidates_.end()) {
            retired_candidates_.push_back(candidate);
        }
        // Incremental refresh still samples the neighborhood before retiring this coordinate.
        if (!build_retired) {
            return;
        }
    }
    if (auto label = build_label(candidate, world)) {
        output.push_back(std::move(*label));
    }
}

void BedLabels::invalidate_frame() {
    if (!candidates_.empty()) {
        retired_first_candidate_ = candidates_.front();
    }
    candidates_.clear();
    labels_.clear();
}

void BedLabels::clear() {
    invalidate_frame();
    retired_candidates_.clear();
    retired_first_candidate_.reset();
    staged_labels_.clear();
    scan_cursor_ = 0;
    refresh_cursor_ = 0;
    player_age_ = -1;
}

}
