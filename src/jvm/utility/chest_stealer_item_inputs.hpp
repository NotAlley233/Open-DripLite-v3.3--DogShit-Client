#pragma once

#include "../../modules/utility/chest_stealer_plan.hpp"
#include "../enchantment_level.hpp"
#include "../jni_objects.hpp"

#include <optional>

namespace opendrip {

enum class GameVersion;
struct Module15TransferStack;
namespace world_entities { struct PlayerItemStack; }

// The bindings and temporary stack references belong to the caller's JNI local frame.
class Module15ItemInputs {
public:
    Module15ItemInputs(JNIEnv* env, GameVersion version, jclass client_type, jobject world, bool allow_axe);

    // Bind before entering per-stack local frames. The transfer reader only needs the basic bindings.
    bool bind(bool classification = false);
    std::optional<Module15Item> read(jobject stack, int32_t slot);
    std::optional<Module15Item> read(const world_entities::PlayerItemStack& stack, int32_t slot, int32_t count);
    Module15TransferStack transfer_stack(jobject stack);
    int32_t stack_count(jobject stack) const;
    int32_t maximum_count(jobject stack) const;

private:
    struct StackItem {
        jobject item = nullptr;
        int32_t id = 0;
        int32_t count = 0;
    };

    bool bind_stack();
    void bind_classification();
    void bind_modern_scores();
    bool is_a(jobject item, jclass type) const;
    bool strict_weapon(jobject item) const;
    int32_t item_id(jobject item) const;
    std::optional<Module15Item> classify(jobject stack, const StackItem& sampled, int32_t slot);
    int32_t group(const StackItem& item, jobject components) const;
    int32_t armor_slot(jobject item, jobject components) const;
    int32_t armor_material(jobject item, jobject components, int32_t group) const;
    int32_t repair_material(jobject components) const;
    float tool_speed(jobject item, jobject components) const;
    float weapon_damage(jobject item, jobject components) const;
    double attribute_amount(jobject components, jobject attribute) const;
    jobject component(jobject components, jobject key) const;

    JNIEnv* env_;
    jobject world_;
    bool modern_, allow_axe_;
    std::optional<JniClassLookup> lookup_;
    bool stack_bound_ = false, classification_bound_ = false;
    EnchantmentLevel protection_, efficiency_, sharpness_, fire_aspect_, power_, flame_;

    jclass stack_class_ = nullptr, item_class_ = nullptr, armor_ = nullptr, tool_ = nullptr;
    jclass axe_ = nullptr, sword_ = nullptr;
    jclass trident_ = nullptr, mace_ = nullptr, bow_ = nullptr, block_item_ = nullptr;
    jmethodID get_item_ = nullptr, get_item_id_ = nullptr, get_maximum_count_ = nullptr;
    jfieldID stack_count_ = nullptr, armor_slot_ = nullptr, legacy_material_ = nullptr;
    jfieldID legacy_efficiency_ = nullptr, legacy_damage_ = nullptr;
    jmethodID ordinal_ = nullptr, get_components_ = nullptr, get_component_ = nullptr;
    jobject equip_key_ = nullptr, repair_key_ = nullptr, tool_key_ = nullptr, modifiers_key_ = nullptr;
    jfieldID repair_items_ = nullptr, tool_rules_ = nullptr, rule_speed_ = nullptr;
    jfieldID optional_value_ = nullptr, float_value_ = nullptr;
    jmethodID holder_count_ = nullptr, holder_at_ = nullptr, holder_value_ = nullptr;
    jmethodID list_size_ = nullptr, list_get_ = nullptr;
    jclass modifier_list_ = nullptr;
    jfieldID modifiers_ = nullptr, entries_ = nullptr, attribute_ = nullptr, modifier_ = nullptr, amount_ = nullptr;
    jobject armor_attribute_ = nullptr, attack_attribute_ = nullptr;
};

}
