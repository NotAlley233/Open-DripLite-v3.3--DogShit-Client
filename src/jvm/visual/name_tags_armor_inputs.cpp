#include "../host_names.hpp"
#include "name_tags_armor_inputs.hpp"

#include "../player_inventory.hpp"
#include "../world_entities.hpp"

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;
using world_entities::get_static_object;

int chain_or_iron(unsigned slot, int rating) {
    switch (slot) {
        case 0: return 2;
        case 1: return (rating == 1 || rating == 4 || rating == 5) ? 1 : 2;
        case 2: return (rating == 1 || rating == 4) ? 1 : 2;
        default: return rating == 1 ? 1 : 2;
    }
}

}

PlayerTagArmorReader::PlayerTagArmorReader(bool modern)
    : modern_(modern), protection_(modern, Enchantment::protection), unbreaking_(modern, Enchantment::unbreaking),
      weapon_levels_{EnchantmentLevel{modern, Enchantment::sharpness},
                     EnchantmentLevel{modern, Enchantment::fire_aspect},
                     EnchantmentLevel{modern, Enchantment::knockback}},
      bow_levels_{EnchantmentLevel{modern, Enchantment::power},
                  EnchantmentLevel{modern, Enchantment::punch},
                  EnchantmentLevel{modern, Enchantment::flame}} {}

bool PlayerTagArmorReader::bind(JNIEnv* env, const JniClassLookup& lookup, jobject world, bool worn, bool held) {
    const auto stack = lookup.find(modern_ ? "cwq" : "zx");
    item_class_ = lookup.find(modern_ ? "cwm" : "zw");
    if (!stack || !item_class_) {
        return false;
    }
    item_id_ = checked_jni(env, host_get_static_method_id(env, item_class_, modern_ ? "a" : "b",
                                                       modern_ ? "(Lcwm;)I" : "(Lzw;)I"));
    if (!item_id_) {
        return false;
    }
    armor_bound_ = bind_armor(env, lookup, world);
    worn_bound_ = worn && armor_bound_;
    held_bound_ = held;
    if (held_bound_) {
        bind_held(env, lookup, stack, world);
    }
    return worn_bound_ || held_bound_;
}

bool PlayerTagArmorReader::bind_armor(JNIEnv* env, const JniClassLookup& lookup, jobject world) {
    armor_ = lookup.find(modern_ ? "cup" : "yj");
    if (!armor_) {
        return false;
    }
    if (modern_) {
        if (!bind_modern_material(env, lookup)) {
            return false;
        }
        dyed_color_ = lookup.find("cze");
        dye_ = dyed_color_ ? checked_jni(env, host_get_static_method_id(env, dyed_color_, "a", "(Lcwq;I)I")) : nullptr;
    } else {
        legacy_material_ = get_field(env, armor_, "m", "Lyj$a;");
        const auto material = lookup.find("yj$a");
        ordinal_ = material ? get_method(env, material, "ordinal", "()I") : nullptr;
        dye_ = get_method(env, item_class_, "a", "(Lzx;I)I");
        if (!legacy_material_ || !ordinal_) {
            return false;
        }
    }
    unbreaking_.prepare(env, lookup, world);
    protection_.prepare(env, lookup, world);
    return true;
}

bool PlayerTagArmorReader::bind_modern_material(JNIEnv* env, const JniClassLookup& lookup) {
    const auto keys = lookup.find("kv");
    const auto components = lookup.find("kr");
    const auto repairable = lookup.find("ddi");
    const auto holders = lookup.find("jv");
    const auto holder = lookup.find("jr");
    if (!keys || !components || !repairable || !holders || !holder) {
        return false;
    }
    components_ = get_method(env, item_class_, "g", "()Lkr;");
    component_ = get_method(env, components, "a", "(Lku;)Ljava/lang/Object;");
    repair_key_ = get_static_object(env, keys, "E", "Lku;");
    repair_items_ = get_field(env, repairable, "c", "Ljv;");
    holder_count_ = get_method(env, holders, "b", "()I");
    holder_at_ = get_method(env, holders, "a", "(I)Ljr;");
    holder_value_ = get_method(env, holder, "a", "()Ljava/lang/Object;");
    bind_modern_rating(env, lookup, keys);
    return components_ && component_ && repair_key_ && repair_items_ &&
           holder_count_ && holder_at_ && holder_value_;
}

void PlayerTagArmorReader::bind_modern_rating(JNIEnv* env, const JniClassLookup& lookup, jclass keys) {
    const auto attributes = lookup.find("bwq");
    const auto modifiers = lookup.find("czh");
    const auto entry = lookup.find("czh$b");
    const auto modifier = lookup.find("bwo");
    modifier_list_ = lookup.find("com.google.common.collect.RegularImmutableList");
    if (!attributes || !modifiers || !entry || !modifier || !modifier_list_) {
        return;
    }
    modifiers_key_ = get_static_object(env, keys, "o", "Lku;");
    armor_attribute_ = get_static_object(env, attributes, "a", "Ljr;");
    modifiers_ = get_field(env, modifiers, "e", "Ljava/util/List;");
    entries_ = get_field(env, modifier_list_, "array", "[Ljava/lang/Object;");
    attribute_ = get_field(env, entry, "c", "Ljr;");
    modifier_ = get_field(env, entry, "d", "Lbwo;");
    amount_ = get_field(env, modifier, "e", "D");
}

int PlayerTagArmorReader::repair_material(JNIEnv* env, jobject components) const {
    const auto repairable = checked_jni(env, env->CallObjectMethod(components, component_, repair_key_));
    const auto holders = repairable ? checked_jni(env, env->GetObjectField(repairable, repair_items_)) : nullptr;
    if (!holders) {
        return 0;
    }
    const auto count = env->CallIntMethod(holders, holder_count_);
    if (clear_jni_error(env) || count == 0) {
        return 0;
    }
    const auto holder = checked_jni(env, env->CallObjectMethod(holders, holder_at_, 0));
    const auto item = holder ? checked_jni(env, env->CallObjectMethod(holder, holder_value_)) : nullptr;
    if (!item || !env->IsInstanceOf(item, item_class_)) {
        return 0;
    }
    const auto id = env->CallStaticIntMethod(item_class_, item_id_, item);
    if (clear_jni_error(env)) {
        return 0;
    }
    switch (id) {
        case 0x34f: return 6;
        case 0x344: return 4;
        case 0x34e: return 3;
        case 0x34a: return 2;
        default: return 0;
    }
}

int PlayerTagArmorReader::armor_rating(JNIEnv* env, jobject components) const {
    if (!modifiers_key_ || !armor_attribute_ || !modifiers_ || !entries_ || !attribute_ || !modifier_ || !amount_) {
        return 0;
    }
    const auto modifiers = checked_jni(env, env->CallObjectMethod(components, component_, modifiers_key_));
    const auto list = modifiers ? checked_jni(env, env->GetObjectField(modifiers, modifiers_)) : nullptr;
    const auto array = list && env->IsInstanceOf(list, modifier_list_) ?
        static_cast<jobjectArray>(checked_jni(env, env->GetObjectField(list, entries_))) : nullptr;
    if (!array) {
        return 0;
    }
    const auto length = env->GetArrayLength(array);
    if (clear_jni_error(env)) {
        return 0;
    }
    for (jsize index = 0; index < length; ++index) {
        const LocalFrame refs(env, 3);
        if (!refs) {
            break;
        }
        const auto entry = checked_jni(env, env->GetObjectArrayElement(array, index));
        const auto attribute = entry ? checked_jni(env, env->GetObjectField(entry, attribute_)) : nullptr;
        if (!attribute || !env->IsSameObject(attribute, armor_attribute_)) {
            continue;
        }
        const auto modifier = checked_jni(env, env->GetObjectField(entry, modifier_));
        if (!modifier) {
            continue;
        }
        const auto amount = env->GetDoubleField(modifier, amount_);
        if (clear_jni_error(env) || !(amount > 0.0 && amount < 7.0)) {
            return 0;
        }
        // The host bridge rounds to float before truncating to a material-table rating.
        const auto rounded = static_cast<float>(amount);
        return rounded < 7.0f ? static_cast<int>(rounded) : 0;
    }
    return 0;
}

int PlayerTagArmorReader::modern_material(JNIEnv* env, jobject item, unsigned slot) const {
    const auto components = checked_jni(env, env->CallObjectMethod(item, components_));
    const int base = components ? repair_material(env, components) : 0;
    return base == 2 ? chain_or_iron(slot, slot != 0 ? armor_rating(env, components) : 0) : base;
}

std::uint32_t PlayerTagArmorReader::dye(JNIEnv* env, jobject item, jobject stack) const {
    if (!dye_) {
        return 0;
    }
    const auto value = modern_ ? env->CallStaticIntMethod(dyed_color_, dye_, stack, 0)
                               : env->CallIntMethod(item, dye_, stack, 0);
    return clear_jni_error(env) ? 0 : static_cast<std::uint32_t>(value);
}

std::optional<PlayerTagEquipmentItem> PlayerTagArmorReader::read_armor(
    JNIEnv* env, const JniClassLookup& lookup, jobject world, jobject stack, jobject item, unsigned slot) {
    if (slot >= 4 || !armor_bound_) {
        return std::nullopt;
    }
    int material = 0;
    if (modern_) {
        material = modern_material(env, item, slot);
    } else if (const auto value = checked_jni(env, env->GetObjectField(item, legacy_material_))) {
        material = env->CallIntMethod(value, ordinal_);
        if (clear_jni_error(env)) {
            material = 0;
        }
    }
    const auto tint = material == 0 ? dye(env, item, stack) : 0;
    const auto unbreaking = unbreaking_.read(env, lookup, world, stack);
    const auto protection = protection_.read(env, lookup, world, stack);
    return make_player_tag_armor(slot, material, tint, protection, unbreaking);
}

PlayerTagEquipment PlayerTagArmorReader::read(JNIEnv* env, const JniClassLookup& lookup, jclass client_type,
                                               jobject world, world_entities::EntitySample& player) {
    PlayerTagEquipment result;
    const auto version = modern_ ? GameVersion::modern : GameVersion::legacy;
    const auto inventory = world_entities::PlayerInventoryView::read(env, version, client_type, player);
    if (!inventory || !inventory->object()) {
        return result;
    }
    const auto worn_slots = worn_bound_ ? result.armor.size() : 0;
    for (unsigned slot = 0; slot < worn_slots; ++slot) {
        const LocalFrame locals(env, 12);
        if (!locals) {
            break;
        }
        const auto worn = inventory->armor_stack(static_cast<jint>(3 - slot));
        if (worn && worn->item && env->IsInstanceOf(worn->item, armor_)) {
            result.armor[slot] = read_armor(env, lookup, world, worn->stack, worn->item, slot);
        }
    }
    if (held_bound_) {
        result.held = read_held(env, lookup, world, *inventory);
    }
    return result;
}

}
