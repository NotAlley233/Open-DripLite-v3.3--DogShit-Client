#include "refill_inventory.hpp"

#include "../minecraft.hpp"
#include "../player_inventory.hpp"
#include "../splash_effects.hpp"

namespace opendrip {

std::optional<HudInventoryHintCounts> read_hud_inventory(
    JNIEnv* env, GameVersion version, jclass client_type, world_entities::EntitySample& player,
    std::string_view first_effect_substring, std::optional<HudInventoryHintCounts> previous_counts) {
    const auto inventory = world_entities::PlayerInventoryView::read(env, version, client_type, player);
    if (!inventory) {
        return std::nullopt;
    }
    if (!inventory->object()) {
        auto counts = previous_counts.value_or(HudInventoryHintCounts{});
        counts.inventory_first = counts.inventory_second = 0;
        return counts;
    }
    const LocalFrame sample_frame(env, 16);
    if (!sample_frame) {
        return std::nullopt;
    }
    const bool legacy = version == GameVersion::legacy;
    const jint second_id = legacy ? 282 : 880;
    const bool match_first = !first_effect_substring.empty();
    SplashEffects splash_effects;
    if (match_first) {
        const JniClassLookup lookup(env, client_type);
        const auto stack_class = lookup.find(legacy ? "zx" : "cwq");
        if (!stack_class || !splash_effects.bind(env, lookup, stack_class, legacy)) {
            return std::nullopt;
        }
    }

    HudInventoryHintCounts counts{};
    constexpr auto inventory_size = world_entities::player_main_inventory_size;
    constexpr jint hotbar_size = 9;
    for (jint offset = 0; offset < inventory_size; ++offset) {
        const jint index = (offset + hotbar_size) % inventory_size;
        const auto stack = inventory->main_stack(index);
        if (!stack) {
            return std::nullopt;
        }
        if (!stack->item) {
            continue;
        }
        const bool hotbar = index < hotbar_size;
        if (match_first) {
            const auto first = inventory->main_stack_matches_splash(index, splash_effects, first_effect_substring);
            if (!first) {
                return std::nullopt;
            }
            if (*first) {
                ++(hotbar ? counts.hotbar_first : counts.inventory_first);
                continue;
            }
        }
        if (stack->id == second_id) {
            ++(hotbar ? counts.hotbar_second : counts.inventory_second);
        }
    }
    return counts;
}

}
