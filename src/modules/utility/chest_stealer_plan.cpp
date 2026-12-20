#include "chest_stealer_plan.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

namespace opendrip {
namespace {

constexpr int group_count = 13;

bool armor_material_is_better(int32_t material, int32_t other) noexcept {
    switch (material) {
    case 1: return other == 0 || other == 3;
    case 2:
    case 4: return other == 0 || other == 1 || other == 3;
    case 3: return other == 0;
    case 6: return true;
    default: return false;
    }
}

bool is_better(const Module15Item& item, const Module15Item& other) noexcept {
    if (item.group < 4) {
        return item.primary_rank == other.primary_rank ? item.secondary_rank > other.secondary_rank
            : armor_material_is_better(item.primary_rank, other.primary_rank);
    }
    if (item.group < 7) {
        return item.rating > other.rating || item.primary_rank > other.primary_rank ||
               (item.group == 6 && item.secondary_rank > other.secondary_rank);
    }
    if (item.group == 7) {
        return item.primary_rank > other.primary_rank || item.secondary_rank > other.secondary_rank;
    }
    return item.item_id == other.item_id && item.count > other.count;
}

bool is_equivalent(const Module15Item& item, const Module15Item& other) noexcept {
    return item.primary_rank == other.primary_rank &&
           (item.group == 7 || item.group < 4 || item.rating == other.rating) &&
           ((item.group == 4 || item.group == 5) || item.secondary_rank == other.secondary_rank);
}

struct Group {
    const Module15Item* best = nullptr;
    std::vector<const Module15Item*> items;
    int64_t count = 0;

    void add(const Module15Item& item) {
        if (!best || is_better(item, *best)) {
            best = &item;
        }
        items.push_back(&item);
        count += item.count;
    }
};

// The stage 5 consumer walks the original plan's bucket chains. Reproduce its
// insertion and bucket growth so slot choice does not depend on this STL.
class ContainerGroups {
public:
    void add(const Module15Item& item) {
        auto& group = groups[static_cast<std::size_t>(item.group)];
        if (!group.best) {
            if (order.size() == buckets_) {
                grow();
            }
            const auto head = find_bucket(item.group, order.end());
            order.insert(head == order.end() ? order.begin() : head, item.group);
        }
        group.add(item);
    }

    std::array<Group, group_count> groups;
    std::vector<int32_t> order;

private:
    using GroupIterator = std::vector<int32_t>::iterator;

    std::size_t bucket(int32_t key) const noexcept { return static_cast<std::size_t>(key) % buckets_; }

    GroupIterator find_bucket(int32_t key, GroupIterator end) {
        return std::find_if(order.begin(), end, [this, key](int32_t group) { return bucket(group) == bucket(key); });
    }

    void grow() {
        // With 13 distinct keys only these growth points are reachable.
        switch (buckets_) {
        case 0: buckets_ = 2; break;
        case 2: buckets_ = 5; break;
        case 5: buckets_ = 11; break;
        default: buckets_ = 23; break;
        }

        auto current = order.begin();
        while (current != order.end()) {
            const auto head = find_bucket(*current, current);
            if (head != current && bucket(*std::prev(current)) != bucket(*current)) {
                const auto after = std::find_if(current, order.end(), [this, current](int32_t group) {
                    return bucket(group) != bucket(*current);
                });
                std::rotate(head, current, after);
                current = after;
            } else {
                ++current;
            }
        }
    }

    std::size_t buckets_ = 0;
};

bool valid_group(int32_t group) noexcept { return group >= 0 && group < group_count; }

void append_counted_group(std::vector<int32_t>& slots, const Group& source, const Group& owned, int32_t limit) {
    if (owned.best && owned.count >= limit) {
        return;
    }

    int64_t accepted_count = 0;
    for (const auto* item : source.items) {
        const auto with_item = accepted_count + item->count;
        if (limit <= 0 || accepted_count == 0 || with_item <= limit) {
            slots.push_back(item->slot);
            accepted_count = with_item;
        }
    }
}

}

void Module15Plan::build(const std::vector<Module15Item>& container, const std::vector<Module15Item>& inventory,
                         const Module15PlanOptions& options) {
    ContainerGroups source;
    std::array<Group, group_count> player;
    for (const auto& item : container) {
        if (valid_group(item.group)) {
            source.add(item);
        }
    }
    for (const auto& item : inventory) {
        if (valid_group(item.group)) {
            player[static_cast<std::size_t>(item.group)].add(item);
        }
    }

    std::vector<int32_t> slots;
    slots.reserve(container.size());
    for (const auto key : source.order) {
        const auto index = static_cast<std::size_t>(key);
        const auto& available = source.groups[index];
        const auto& owned = player[index];
        if (key < 8) {
            if (!owned.best || (!is_better(*owned.best, *available.best) && !is_equivalent(*owned.best, *available.best))) {
                slots.push_back(available.best->slot);
            }
        } else if (key == 12) {
            for (const auto* item : available.items) {
                slots.push_back(item->slot);
            }
        } else {
            const auto limit = key == 11 ? options.group11_limit : options.other_group_limit;
            append_counted_group(slots, available, owned, limit);
        }
    }
    slots_ = std::move(slots);
    next_ = 0;
}

std::optional<int32_t> Module15Plan::take_next() noexcept {
    return next_ >= slots_.size() ? std::nullopt : std::optional(slots_[next_++]);
}

void Module15Plan::clear() noexcept {
    slots_.clear();
    next_ = 0;
}

}
