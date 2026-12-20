#include "auto_item_selection.hpp"

#include "auto_item.hpp"

namespace opendrip {
namespace {

int32_t best_weapon(const BlockingAxeWeaponBar& weapons) noexcept {
    float highest = 0.0f;
    int32_t selected = blocking_axe_no_slot;
    for (std::size_t index = 0; index < weapons.size(); ++index) {
        const auto& weapon = weapons[index];
        if (!weapon) {
            continue;
        }
        float damage = weapon->damage;
        if (weapon->sharpness > 0) {
            damage += static_cast<float>(weapon->sharpness - 1) * 1.25f;
        }
        if (damage > highest) {
            highest = damage;
            selected = static_cast<int32_t>(index);
        }
    }
    return selected;
}

int32_t best_tool(const BlockingAxeToolBar& tools) noexcept {
    float fastest = 1.0f;
    int32_t selected = blocking_axe_no_slot;
    for (std::size_t index = 0; index < tools.size(); ++index) {
        const auto& tool = tools[index];
        if (!tool || !(tool->speed > 1.0f)) {
            continue;
        }
        float speed = tool->speed;
        if (tool->efficiency > 0) {
            const auto level = static_cast<uint32_t>(tool->efficiency);
            speed += static_cast<float>(static_cast<int32_t>(level * level + 1));
        }
        if (speed > fastest) {
            fastest = speed;
            selected = static_cast<int32_t>(index);
        }
    }
    return selected;
}

} // namespace

BlockingAxeSelectionDecision BlockingAxeSelection::step(const BlockingAxeSelectionOptions& options,
                                                       const BlockingAxeSelectionQueries& queries) {
    constexpr auto weapon = BlockingAxeSelectionPath::weapon;
    constexpr auto tool = BlockingAxeSelectionPath::tool;
    std::optional<BlockingAxeSelectionHit> hit;
    const auto crosshair = [&] {
        if (!hit) {
            hit = queries.hit(queries.context);
        }
        return *hit;
    };
    const auto weapon_slot = options.weapons && attack_latched_ && crosshair() == BlockingAxeSelectionHit::entity
        ? best_weapon(queries.weapons(queries.context)) : blocking_axe_no_slot;
    clear_attack();
    if (weapon_slot != blocking_axe_no_slot) {
        return {weapon, weapon_slot};
    }
    if (!options.tools) {
        return {};
    }
    if (options.require_crouch && !queries.crouching(queries.context)) {
        mining_ticks_ = 0;
        return {tool, blocking_axe_restore};
    }
    if (!queries.mining(queries.context)) {
        mining_ticks_ = 0;
        return {tool, crosshair() == BlockingAxeSelectionHit::block ? blocking_axe_no_slot : blocking_axe_restore};
    }
    mining_ticks_ = static_cast<int32_t>(static_cast<uint32_t>(mining_ticks_) + 1);
    if (mining_ticks_ < options.mining_delay) {
        return {tool, blocking_axe_no_slot};
    }
    if (crosshair() != BlockingAxeSelectionHit::block) {
        return {tool, blocking_axe_restore};
    }
    const auto tools = queries.tools(queries.context);
    return {tool, tools ? best_tool(*tools) : blocking_axe_no_slot};
}

}
