#include "item_esp.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace opendrip {
namespace {

using MaterialIds = std::array<std::int32_t, 5>;

MaterialIds material_ids(std::int32_t revision) {
    if (revision < 29) return {264, 388, 265, 266, 322};
    if (revision < 32) return {529, 760, 530, 531, 587};
    if (revision < 37) return {578, 827, 579, 580, 650};
    if (revision < 41) return {686, 687, 692, 696, 766};
    if (revision < 44) return {722, 723, 728, 732, 802};
    if (revision == 44) return {739, 740, 745, 749, 819};
    if (revision < 46) return {760, 761, 766, 770, 840};
    if (revision < 48) return {764, 765, 770, 774, 844};
    if (revision < 50) return {801, 802, 807, 811, 881};
    if (revision == 50) return {804, 805, 810, 814, 884};
    if (revision < 52) return {805, 806, 811, 815, 884};
    if (revision < 54) return {827, 828, 833, 837, 906};
    return {836, 837, 842, 846, 915};
}

std::uint32_t color_channel(float component) {
    const float scaled = component * 255.0f;
    // CVTTSS2SI yields an integer-indefinite result whose low 32 bits are zero.
    constexpr float limit = 0x1p63f;
    if (!(scaled >= -limit && scaled < limit)) {
        return 0;
    }
    return static_cast<std::uint32_t>(static_cast<std::int64_t>(scaled));
}

double range_limit(std::int32_t range) {
    const auto bits = static_cast<std::uint32_t>(range) * static_cast<std::uint32_t>(range);
    std::int32_t squared_range;
    std::memcpy(&squared_range, &bits, sizeof(squared_range));
    return squared_range;
}

float height_offset(float age, float phase) {
    const auto sine = static_cast<float>(std::sin(static_cast<double>(age / 10.0f + phase)));
    return sine * 0.1f + 0.1f;
}

}

DroppedItemClassifier::DroppedItemClassifier(std::int32_t revision) : material_ids_(material_ids(revision)) {}

std::optional<DroppedItemCategory> DroppedItemClassifier::material(std::int32_t id) const {
    const auto found = std::find(material_ids_.begin(), material_ids_.end(), id);
    if (found == material_ids_.end()) {
        return std::nullopt;
    }
    return static_cast<DroppedItemCategory>(found - material_ids_.begin());
}

DroppedItemCategory DroppedItemClassifier::category(const DroppedItemSample& item) const {
    if (item.selected_category) {
        return *item.selected_category;
    }
    return material(item.item_id).value_or(item.weapon || item.bow ? DroppedItemCategory::weapons
                                                                  : DroppedItemCategory::other);
}

bool DroppedItemRange::excludes(const std::array<double, 3>& position) const {
    if (setting == 0) {
        return false;
    }
    const auto x = origin[0] - position[0];
    const auto y = origin[1] - position[1];
    const auto z = origin[2] - position[2];
    return std::sqrt((y * y + x * x) + z * z) > range_limit(setting);
}

void DroppedItems::update(std::int32_t player_age, std::int32_t revision, const std::array<double, 3>& range_origin,
                          const std::vector<DroppedItemSample>& items, const DroppedItemConfig& config) {
    if (!needs_rebuild(player_age)) {
        return;
    }

    const DroppedItemClassifier classifier(revision);
    const DroppedItemRange range{config.range, range_origin};
    records_.reserve(items.size());
    records_.clear();
    for (const auto& item : items) {
        if (range.excludes(item.position)) {
            continue;
        }

        const auto& category = config.categories[static_cast<std::size_t>(classifier.category(item))];
        if (!category.enabled) {
            continue;
        }

        auto minimum = item.bounds_min;
        auto maximum = item.bounds_max;
        if (item.amount >= 2) {
            for (std::size_t axis = 0; axis < minimum.size(); ++axis) {
                minimum[axis] -= 0.0375;
                maximum[axis] += 0.0375;
            }
        }
        const auto age = static_cast<float>(item.age);
        const auto& rgb = category.rgb;
        const auto packed = 0xff000000u | (color_channel(rgb[0]) << 16) |
                            (color_channel(rgb[1]) << 8) | color_channel(rgb[2]);
        records_.push_back({minimum, maximum, item.position, item.previous_position, age, item.phase,
                            height_offset(age + 1.0f, item.phase), height_offset(age, item.phase),
                            item.item_id, item.amount, rgb, packed});
    }
    player_age_ = player_age;
}

}
