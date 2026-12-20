#pragma once

#include "../../modules/visual/name_tags_equipment.hpp"
#include "../enchantment_level.hpp"

namespace opendrip {

namespace world_entities {
class EntitySample;
class PlayerInventoryView;
}

// Both equipment paths are bound and used within one stage-2 capture.
class PlayerTagArmorReader {
public:
    explicit PlayerTagArmorReader(bool modern);
    bool bind(JNIEnv* env, const JniClassLookup& lookup, jobject world, bool worn, bool held);
    PlayerTagEquipment read(JNIEnv* env, const JniClassLookup& lookup, jclass client_type, jobject world,
                            world_entities::EntitySample& player);

private:
    bool bind_armor(JNIEnv* env, const JniClassLookup& lookup, jobject world);
    bool bind_modern_material(JNIEnv* env, const JniClassLookup& lookup);
    void bind_modern_rating(JNIEnv* env, const JniClassLookup& lookup, jclass keys);
    void bind_held(JNIEnv* env, const JniClassLookup& lookup, jclass stack, jobject world);
    void bind_modern_held(JNIEnv* env, const JniClassLookup& lookup, jclass stack);
    std::optional<PlayerTagEquipmentItem> read_armor(
        JNIEnv* env, const JniClassLookup& lookup, jobject world, jobject stack, jobject item, unsigned slot);
    std::optional<PlayerTagEquipmentItem> read_held(
        JNIEnv* env, const JniClassLookup& lookup, jobject world, const world_entities::PlayerInventoryView& inventory);
    std::optional<PlayerTagEquipmentItem> classify_held(
        JNIEnv* env, const JniClassLookup& lookup, jobject world, jobject stack, jobject item, int id);
    jint held_armor_slot(JNIEnv* env, jobject item) const;
    float held_tool_speed(JNIEnv* env, jobject item) const;
    std::optional<std::uint32_t> held_block_color(JNIEnv* env, jobject item) const;
    PlayerTagEquipmentItem held_potion(JNIEnv* env, jobject stack, jobject item) const;
    int modern_material(JNIEnv* env, jobject item, unsigned slot) const;
    int repair_material(JNIEnv* env, jobject components) const;
    int armor_rating(JNIEnv* env, jobject components) const;
    std::uint32_t dye(JNIEnv* env, jobject item, jobject stack) const;

    bool modern_;
    bool armor_bound_ = false, worn_bound_ = false, held_bound_ = false;
    EnchantmentLevel protection_, unbreaking_;
    std::array<EnchantmentLevel, 3> weapon_levels_, bow_levels_;
    jclass armor_ = nullptr, item_class_ = nullptr, dyed_color_ = nullptr, modifier_list_ = nullptr;
    jfieldID legacy_material_ = nullptr, repair_items_ = nullptr;
    jfieldID modifiers_ = nullptr, entries_ = nullptr, attribute_ = nullptr, modifier_ = nullptr, amount_ = nullptr;
    jmethodID ordinal_ = nullptr, dye_ = nullptr;
    jmethodID components_ = nullptr, component_ = nullptr, item_id_ = nullptr;
    jmethodID holder_count_ = nullptr, holder_at_ = nullptr, holder_value_ = nullptr;
    jobject repair_key_ = nullptr, modifiers_key_ = nullptr, armor_attribute_ = nullptr;

    jclass shovel_ = nullptr, pickaxe_ = nullptr, hoe_ = nullptr, axe_ = nullptr, sword_ = nullptr;
    jclass trident_ = nullptr, mace_ = nullptr, bow_ = nullptr, block_item_ = nullptr;
    jclass potion_ = nullptr, splash_ = nullptr, legacy_tool_ = nullptr;
    jfieldID armor_slot_ = nullptr, efficiency_ = nullptr, map_color_ = nullptr;
    jfieldID tool_rules_ = nullptr, rule_speed_ = nullptr, optional_value_ = nullptr, float_value_ = nullptr;
    jmethodID metadata_ = nullptr, block_ = nullptr, default_state_ = nullptr;
    jmethodID map_color_object_ = nullptr, potion_color_ = nullptr, stack_component_ = nullptr;
    jmethodID list_size_ = nullptr, list_get_ = nullptr, equipment_ordinal_ = nullptr;
    jobject tool_key_ = nullptr, equip_key_ = nullptr, potion_key_ = nullptr;
};

}
