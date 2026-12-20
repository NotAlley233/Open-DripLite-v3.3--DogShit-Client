#include "../host_names.hpp"
#include "name_tags_armor_inputs.hpp"

#include "../../modules/visual/name_tags_held_item.hpp"
#include "../player_inventory.hpp"
#include "../world_entities.hpp"

#include <utility>

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;
using world_entities::get_static_object;

constexpr std::uint32_t opaque = 0xff000000u;
constexpr std::uint32_t white = 0xffffffffu;

bool is_a(JNIEnv* env, jobject item, jclass type) {
    return type && env->IsInstanceOf(item, type);
}

}

void PlayerTagArmorReader::bind_held(JNIEnv* env, const JniClassLookup& lookup, jclass stack, jobject world) {
    shovel_ = lookup.find(modern_ ? "cxt" : "aaq");
    pickaxe_ = lookup.find(modern_ ? "cxh" : "aag");
    hoe_ = lookup.find(modern_ ? "cwg" : "zv");
    axe_ = lookup.find(modern_ ? "cus" : "yl");
    sword_ = lookup.find(modern_ ? "cye" : "aay");
    bow_ = lookup.find(modern_ ? "cva" : "yt");
    block_item_ = lookup.find(modern_ ? "cuw" : "yo");
    potion_ = lookup.find(modern_ ? "cxk" : "aai");
    if (block_item_) {
        block_ = get_method(env, block_item_, "d", modern_ ? "()Ldjn;" : "()Lafh;");
        const auto block_type = lookup.find(modern_ ? "djn" : "afh");
        const auto color_type = lookup.find(modern_ ? "ete" : "arn");
        if (block_type) {
            map_color_object_ = get_method(env, block_type, modern_ ? "w" : "g", modern_ ? "()Lete;" : "(Lalz;)Larn;");
            if (!modern_) {
                default_state_ = get_method(env, block_type, "Q", "()Lalz;");
            }
        }
        map_color_ = color_type ? get_field(env, color_type, modern_ ? "ak" : "L", "I") : nullptr;
    }
    if (modern_) {
        bind_modern_held(env, lookup, stack);
    } else {
        metadata_ = get_method(env, stack, "i", "()I");
        potion_color_ = get_method(env, item_class_, "a", "(Lzx;I)I");
        armor_slot_ = armor_ ? get_field(env, armor_, "b", "I") : nullptr;
        legacy_tool_ = lookup.find("za");
        efficiency_ = legacy_tool_ ? get_field(env, legacy_tool_, "a", "F") : nullptr;
    }
    for (auto& level : weapon_levels_) {
        level.prepare(env, lookup, world);
    }
    for (auto& level : bow_levels_) {
        level.prepare(env, lookup, world);
    }
    unbreaking_.prepare(env, lookup, world);
}

void PlayerTagArmorReader::bind_modern_held(JNIEnv* env, const JniClassLookup& lookup, jclass stack) {
    trident_ = lookup.find("cyj");
    mace_ = lookup.find("cxc");
    splash_ = lookup.find("cyb");
    const auto keys = lookup.find("kv");
    const auto contents = lookup.find("cyp");
    potion_key_ = get_static_object(env, keys, "Q", "Lku;");
    potion_color_ = contents ? get_method(env, contents, "b", "()I") : nullptr;
    stack_component_ = get_method(env, stack, "a", "(Lku;)Ljava/lang/Object;");

    if (!components_ || !component_) {
        const auto components = lookup.find("kr");
        components_ = get_method(env, item_class_, "g", "()Lkr;");
        component_ = components ? get_method(env, components, "a", "(Lku;)Ljava/lang/Object;") : nullptr;
    }
    equip_key_ = get_static_object(env, keys, "D", "Lku;");
    const auto equippable = lookup.find("dev");
    const auto slot = lookup.find("buu");
    armor_slot_ = equippable ? get_field(env, equippable, "c", "Lbuu;") : nullptr;
    equipment_ordinal_ = slot ? get_method(env, slot, "ordinal", "()I") : nullptr;

    tool_key_ = get_static_object(env, keys, "B", "Lku;");
    const auto tool = lookup.find("czs");
    const auto rule = lookup.find("czs$a");
    const auto optional = checked_jni(env, host_find_class(env, "java/util/Optional"));
    const auto value = checked_jni(env, host_find_class(env, "java/lang/Float"));
    const auto list = checked_jni(env, host_find_class(env, "java/util/List"));
    tool_rules_ = tool ? get_field(env, tool, "c", "Ljava/util/List;") : nullptr;
    rule_speed_ = rule ? get_field(env, rule, "d", "Ljava/util/Optional;") : nullptr;
    optional_value_ = optional ? get_field(env, optional, "value", "Ljava/lang/Object;") : nullptr;
    float_value_ = value ? get_field(env, value, "value", "F") : nullptr;
    list_size_ = list ? get_method(env, list, "size", "()I") : nullptr;
    list_get_ = list ? get_method(env, list, "get", "(I)Ljava/lang/Object;") : nullptr;
}

std::optional<PlayerTagEquipmentItem> PlayerTagArmorReader::read_held(
    JNIEnv* env, const JniClassLookup& lookup, jobject world, const world_entities::PlayerInventoryView& inventory) {
    const LocalFrame refs(env, 12);
    if (!refs) {
        return std::nullopt;
    }
    const auto held = inventory.selected_stack();
    return held && held->stack ? classify_held(env, lookup, world, held->stack, held->item, held->id)
                               : std::nullopt;
}

std::optional<PlayerTagEquipmentItem> PlayerTagArmorReader::classify_held(
    JNIEnv* env, const JniClassLookup& lookup, jobject world, jobject stack, jobject item, int id) {
    if (is_a(env, item, armor_)) {
        return read_armor(env, lookup, world, stack, item, static_cast<unsigned>(held_armor_slot(env, item)));
    }
    const std::array<std::pair<jclass, std::uint8_t>, 3> tools{{{shovel_, 0x27}, {pickaxe_, 0x22}, {hoe_, 0x16}}};
    for (const auto& [type, glyph] : tools) {
        if (is_a(env, item, type)) {
            return PlayerTagEquipmentItem{glyph, player_tag_tool_color(held_tool_speed(env, item))};
        }
    }

    PlayerTagEquipmentItem result;
    if (is_a(env, item, axe_)) {
        result = {0x02, player_tag_tool_color(held_tool_speed(env, item))};
    } else if (is_a(env, item, trident_)) {
        result = {0x2c, white};
    } else if (is_a(env, item, mace_)) {
        result = {0x1e, white};
    } else if (is_a(env, item, sword_)) {
        result = {0x2a, player_tag_sword_color(modern_, id)};
    } else if (is_a(env, item, bow_)) {
        result = {0x05, white};
    }
    if (result.glyph) {
        const bool bow = result.glyph == 0x05;
        auto& readers = bow ? bow_levels_ : weapon_levels_;
        const std::size_t first = bow ? 4 : 1;
        for (std::size_t index = 0; index < readers.size(); ++index) {
            result.levels[first + index] = readers[index].read(env, lookup, world, stack);
            result.positive_levels += result.levels[first + index] > 0;
        }
        result.levels[7] = unbreaking_.read(env, lookup, world, stack);
        result.positive_levels += result.levels[7] > 0;
        return result;
    }

    if (const auto glyph = fixed_player_tag_held_glyph(modern_, id)) {
        return PlayerTagEquipmentItem{glyph, white};
    }
    if (is_player_tag_wool(modern_, id)) {
        if (!modern_ && metadata_) {
            const auto metadata = env->CallIntMethod(stack, metadata_);
            if (!clear_jni_error(env)) {
                if (const auto color = player_tag_wool_metadata_color(metadata)) {
                    return PlayerTagEquipmentItem{0x30, *color};
                }
            }
        }
        const auto color = held_block_color(env, item);
        return color ? std::optional(PlayerTagEquipmentItem{0x30, *color}) : std::nullopt;
    }
    if (const auto color = held_block_color(env, item)) {
        return PlayerTagEquipmentItem{0x03, *color};
    }
    if (is_a(env, item, potion_)) {
        return held_potion(env, stack, item);
    }
    return std::nullopt;
}

jint PlayerTagArmorReader::held_armor_slot(JNIEnv* env, jobject item) const {
    if (!armor_slot_) {
        return -1;
    }
    if (!modern_) {
        const auto slot = env->GetIntField(item, armor_slot_);
        return clear_jni_error(env) ? -1 : slot;
    }
    if (!components_ || !component_ || !equip_key_ || !equipment_ordinal_) {
        return -1;
    }
    const auto components = checked_jni(env, env->CallObjectMethod(item, components_));
    const auto equip = components ? checked_jni(env, env->CallObjectMethod(components, component_, equip_key_)) : nullptr;
    if (!equip) {
        return -1;
    }
    const auto slot = checked_jni(env, env->GetObjectField(equip, armor_slot_));
    if (!slot) {
        return 0;
    }
    const auto ordinal = env->CallIntMethod(slot, equipment_ordinal_);
    return clear_jni_error(env) ? 0 : ordinal;
}

float PlayerTagArmorReader::held_tool_speed(JNIEnv* env, jobject item) const {
    if (!modern_) {
        // On HotSpot the legacy hoe's slot aliases the material reference. Use the default color.
        if (!efficiency_ || !is_a(env, item, legacy_tool_)) {
            return 0.0f;
        }
        const auto speed = env->GetFloatField(item, efficiency_);
        return clear_jni_error(env) ? 0.0f : speed;
    }
    if (!components_ || !component_ || !tool_key_ || !tool_rules_ || !rule_speed_ ||
        !optional_value_ || !float_value_ || !list_size_ || !list_get_) {
        return 0.0f;
    }
    const auto components = checked_jni(env, env->CallObjectMethod(item, components_));
    const auto tool = components ? checked_jni(env, env->CallObjectMethod(components, component_, tool_key_)) : nullptr;
    const auto rules = tool ? checked_jni(env, env->GetObjectField(tool, tool_rules_)) : nullptr;
    if (!rules) {
        return 0.0f;
    }
    const auto count = env->CallIntMethod(rules, list_size_);
    if (clear_jni_error(env)) {
        return 0.0f;
    }
    for (jint index = 0; index < count; ++index) {
        const LocalFrame refs(env, 3);
        if (!refs) {
            return 0.0f;
        }
        const auto rule = checked_jni(env, env->CallObjectMethod(rules, list_get_, index));
        const auto speed = rule ? checked_jni(env, env->GetObjectField(rule, rule_speed_)) : nullptr;
        const auto value = speed ? checked_jni(env, env->GetObjectField(speed, optional_value_)) : nullptr;
        if (value) {
            const auto numeric = env->GetFloatField(value, float_value_);
            return clear_jni_error(env) ? 0.0f : numeric;
        }
    }
    return 0.0f;
}

std::optional<std::uint32_t> PlayerTagArmorReader::held_block_color(JNIEnv* env, jobject item) const {
    if (!block_ || !is_a(env, item, block_item_)) {
        return std::nullopt;
    }
    const auto block = checked_jni(env, env->CallObjectMethod(item, block_));
    if (!block) {
        return std::nullopt;
    }
    if (!map_color_object_ || !map_color_ || (!modern_ && !default_state_)) {
        return white;
    }
    jobject color = nullptr;
    if (modern_) {
        color = checked_jni(env, env->CallObjectMethod(block, map_color_object_));
    } else if (const auto state = checked_jni(env, env->CallObjectMethod(block, default_state_))) {
        color = checked_jni(env, env->CallObjectMethod(block, map_color_object_, state));
    }
    if (!color) {
        return white;
    }
    const auto rgb = env->GetIntField(color, map_color_);
    return clear_jni_error(env) || rgb == 0 ? white : opaque | static_cast<std::uint32_t>(rgb);
}

PlayerTagEquipmentItem PlayerTagArmorReader::held_potion(JNIEnv* env, jobject stack, jobject item) const {
    bool splash = false;
    jint rgb = 0;
    if (modern_) {
        splash = is_a(env, item, splash_);
        if (stack_component_ && potion_key_ && potion_color_) {
            const auto contents = checked_jni(env, env->CallObjectMethod(stack, stack_component_, potion_key_));
            if (contents) {
                rgb = env->CallIntMethod(contents, potion_color_);
                if (clear_jni_error(env)) {
                    rgb = 0;
                }
            }
        }
    } else {
        if (metadata_) {
            const auto metadata = env->CallIntMethod(stack, metadata_);
            splash = !clear_jni_error(env) && (metadata & (1 << 14));
        }
        if (potion_color_) {
            rgb = env->CallIntMethod(item, potion_color_, stack, 0);
            if (clear_jni_error(env)) {
                rgb = 0;
            }
        }
    }
    return {static_cast<std::uint8_t>(splash ? 0x29 : 0x23), opaque | static_cast<std::uint32_t>(rgb)};
}

}
