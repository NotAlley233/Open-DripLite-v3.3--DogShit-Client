#include "../host_names.hpp"
#include "auto_item_selection_inputs.hpp"

#include "auto_item_bucket_inputs.hpp"
#include "client_mining.hpp"
#include "../enchantment_level.hpp"
#include "../settings/friends_target.hpp"
#include "../world_entities.hpp"

#include <algorithm>

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

struct SelectionInventoryProfile {
    const char* at_signature;
    const char* item_class;
    const char* item_method;
    const char* item_signature;
    const char* id_method;
    const char* id_signature;
    const char* speed_signature;
};

constexpr SelectionInventoryProfile legacy_inventory{
    "(I)Lzx;", "zw", "b", "()Lzw;", "b", "(Lzw;)I", "(Lafh;)F",
};
constexpr SelectionInventoryProfile modern_inventory{
    "(I)Lcwq;", "cwm", "h", "()Lcwm;", "a", "(Lcwm;)I", "(Ldwy;)F",
};

jobject static_object(JNIEnv* env, const JniClassLookup& lookup, const char* owner,
                      const char* name, const char* signature) {
    const auto type = lookup.find(owner);
    if (!type) {
        return nullptr;
    }
    const auto field = checked_jni(env, host_get_static_field_id(env, type, name, signature));
    return field ? checked_jni(env, env->GetStaticObjectField(type, field)) : nullptr;
}

struct StackSlot {
    jobject stack;
    jobject item;
};

class StackReader {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, bool modern, jobject inventory) {
        const auto& profile = modern ? modern_inventory : legacy_inventory;
        const auto inventory_type = checked_jni(env, env->GetObjectClass(inventory));
        const auto stack_type = lookup.find(modern ? "cwq" : "zx");
        item_type_ = lookup.find(profile.item_class);
        if (!inventory_type || !stack_type || !item_type_) {
            return false;
        }
        at_ = get_method(env, inventory_type, "a", profile.at_signature);
        item_ = get_method(env, stack_type, profile.item_method, profile.item_signature);
        id_ = checked_jni(env, host_get_static_method_id(env, item_type_, profile.id_method, profile.id_signature));
        return at_ && item_ && id_;
    }

    std::optional<StackSlot> read(JNIEnv* env, jobject inventory, jint index) const {
        const auto stack = checked_jni(env, env->CallObjectMethod(inventory, at_, index));
        if (!stack) {
            return std::nullopt;
        }
        const auto item = checked_jni(env, env->CallObjectMethod(stack, item_));
        if (item) {
            const auto id = env->CallStaticIntMethod(item_type_, id_, item);
            if (!clear_jni_error(env) && id != 0) {
                return StackSlot{stack, item};
            }
            env->DeleteLocalRef(item);
        }
        env->DeleteLocalRef(stack);
        return std::nullopt;
    }

private:
    jclass item_type_ = nullptr;
    jmethodID at_ = nullptr, item_ = nullptr, id_ = nullptr;
};

class WeaponDamage {
public:
    void bind(JNIEnv* env, const JniClassLookup& lookup, bool modern) {
        modern_ = modern;
        sword_ = lookup.find(modern ? "cye" : "aay");
        if (!modern) {
            old_damage_ = sword_ ? get_field(env, sword_, "a", "F") : nullptr;
            return;
        }
        trident_ = lookup.find("cyj");
        mace_ = lookup.find("cxc");
        component_key_ = static_object(env, lookup, "kv", "o", "Lku;");
        attack_damage_ = static_object(env, lookup, "bwq", "c", "Ljr;");
        const auto item_type = lookup.find("cwm");
        const auto components_type = lookup.find("kr");
        const auto modifiers_type = lookup.find("czh");
        array_list_ = lookup.find("com.google.common.collect.RegularImmutableList");
        const auto entry_type = lookup.find("czh$b");
        const auto modifier_type = lookup.find("bwo");
        if (!item_type || !components_type || !modifiers_type || !array_list_ || !entry_type || !modifier_type) {
            return;
        }
        components_ = get_method(env, item_type, "g", "()Lkr;");
        component_ = get_method(env, components_type, "a", "(Lku;)Ljava/lang/Object;");
        modifiers_ = get_field(env, modifiers_type, "e", "Ljava/util/List;");
        array_ = get_field(env, array_list_, "array", "[Ljava/lang/Object;");
        attribute_ = get_field(env, entry_type, "c", "Ljr;");
        modifier_ = get_field(env, entry_type, "d", "Lbwo;");
        amount_ = get_field(env, modifier_type, "e", "D");
    }

    bool accepts(JNIEnv* env, jobject item) const {
        return (sword_ && env->IsInstanceOf(item, sword_)) ||
               (trident_ && env->IsInstanceOf(item, trident_)) ||
               (mace_ && env->IsInstanceOf(item, mace_));
    }

    float read(JNIEnv* env, jobject item) const {
        if (!modern_) {
            const auto damage = old_damage_ ? env->GetFloatField(item, old_damage_) : 0.f;
            return clear_jni_error(env) ? 0.f : damage;
        }
        if (!components_ || !component_ || !component_key_ || !attack_damage_ ||
            !modifiers_ || !array_ || !attribute_ || !modifier_ || !amount_) {
            return 0.f;
        }
        const LocalFrame values(env, 4);
        if (!values) {
            return 0.f;
        }
        const auto components = checked_jni(env, env->CallObjectMethod(item, components_));
        const auto component = components ?
            checked_jni(env, env->CallObjectMethod(components, component_, component_key_)) : nullptr;
        const auto list = component ? checked_jni(env, env->GetObjectField(component, modifiers_)) : nullptr;
        const auto entries = list && env->IsInstanceOf(list, array_list_) ?
            static_cast<jobjectArray>(checked_jni(env, env->GetObjectField(list, array_))) : nullptr;
        if (!entries) {
            return 0.f;
        }
        const auto count = env->GetArrayLength(entries);
        if (clear_jni_error(env)) {
            return 0.f;
        }
        for (jsize index = 0; index < count; ++index) {
            const LocalFrame refs(env, 3);
            if (!refs) {
                return 0.f;
            }
            const auto entry = checked_jni(env, env->GetObjectArrayElement(entries, index));
            const auto attribute = entry ? checked_jni(env, env->GetObjectField(entry, attribute_)) : nullptr;
            if (!attribute || !env->IsSameObject(attribute, attack_damage_)) {
                continue;
            }
            const auto modifier = checked_jni(env, env->GetObjectField(entry, modifier_));
            if (modifier) {
                const auto amount = env->GetDoubleField(modifier, amount_);
                return clear_jni_error(env) ? 0.f : static_cast<float>(amount);
            }
        }
        return 0.f;
    }

private:
    bool modern_ = false;
    jclass sword_ = nullptr, trident_ = nullptr, mace_ = nullptr, array_list_ = nullptr;
    jobject component_key_ = nullptr, attack_damage_ = nullptr;
    jmethodID components_ = nullptr, component_ = nullptr;
    jfieldID old_damage_ = nullptr, modifiers_ = nullptr, array_ = nullptr;
    jfieldID attribute_ = nullptr, modifier_ = nullptr, amount_ = nullptr;
};

jobject tool_material(JNIEnv* env, const JniClassLookup& lookup, GameVersion version, jobject world, jobject hit) {
    const auto cell = read_crosshair_block_cell(env, version, lookup, hit);
    const auto position = cell ? make_block_position(env, version, lookup, *cell) : nullptr;
    const auto world_type = position ? checked_jni(env, env->GetObjectClass(world)) : nullptr;
    const bool modern = version == GameVersion::modern;
    const auto get_state = world_type ? get_method(env, world_type, modern ? "a_" : "p",
                                                   modern ? "(Lji;)Ldwy;" : "(Lcj;)Lalz;") : nullptr;
    const auto state = get_state ? checked_jni(env, env->CallObjectMethod(world, get_state, position)) : nullptr;
    if (modern || !state) {
        return state;
    }
    const auto state_type = checked_jni(env, env->GetObjectClass(state));
    const auto get_block = state_type ? get_method(env, state_type, "c", "()Lafh;") : nullptr;
    return get_block ? checked_jni(env, env->CallObjectMethod(state, get_block)) : nullptr;
}

}

BlockingAxeSelectionInputs::BlockingAxeSelectionInputs(
    JNIEnv* env, GameVersion version, jclass client_type, jobject client, jobject world, jobject player,
    std::optional<bool>* mining_cache)
    : env_(env), version_(version), client_type_(client_type), client_(client), world_(world), player_(player),
      mining_cache_(mining_cache) {}

BlockingAxeSelectionQueries BlockingAxeSelectionInputs::queries() {
    return {
        this,
        [](void* context) { return static_cast<BlockingAxeSelectionInputs*>(context)->hit(); },
        [](void* context) { return static_cast<BlockingAxeSelectionInputs*>(context)->crouching(); },
        [](void* context) { return static_cast<BlockingAxeSelectionInputs*>(context)->mining(); },
        [](void* context) { return static_cast<BlockingAxeSelectionInputs*>(context)->weapons(); },
        [](void* context) { return static_cast<BlockingAxeSelectionInputs*>(context)->tools(); },
    };
}

std::optional<BlockingAxeInput> BlockingAxeSelectionInputs::inventory() {
    if (!inventory_read_) {
        inventory_ = read_blocking_axe_bucket_inventory(env_, version_, client_type_, player_);
        inventory_read_ = true;
    }
    return inventory_;
}

BlockingAxeSelectionHit BlockingAxeSelectionInputs::hit() {
    if (!env_ || !client_ || !client_type_ || env_->ExceptionCheck()) {
        return BlockingAxeSelectionHit::missing;
    }
    const LocalFrame refs(env_, 1);
    const auto result = refs ? read_crosshair_hit(env_, version_, client_type_, client_).value_or(nullptr) : nullptr;
    const auto kind = read_crosshair_hit_kind(env_, version_, result);
    return kind && *kind >= 0 && *kind <= 2 ? static_cast<BlockingAxeSelectionHit>(*kind)
                                           : BlockingAxeSelectionHit::missing;
}

bool BlockingAxeSelectionInputs::crouching() const {
    if (!env_ || !player_ || env_->ExceptionCheck()) {
        return false;
    }
    const LocalFrame refs(env_, 1);
    const auto type = refs ? checked_jni(env_, env_->GetObjectClass(player_)) : nullptr;
    const auto method = type ?
        get_method(env_, type, version_ == GameVersion::modern ? "cd" : "av", "()Z") : nullptr;
    const bool down = method && env_->CallBooleanMethod(player_, method) != JNI_FALSE;
    return !clear_jni_error(env_) && down;
}

bool BlockingAxeSelectionInputs::mining() const {
    return read_client_mining(env_, version_, client_type_, client_, mining_cache_);
}

BlockingAxeWeaponBar BlockingAxeSelectionInputs::weapons() {
    BlockingAxeWeaponBar hotbar{};
    const auto selected = inventory();
    if (!selected) {
        return hotbar;
    }
    const LocalFrame refs(env_, 32);
    if (!refs) {
        return hotbar;
    }
    const bool modern = version_ == GameVersion::modern;
    const JniClassLookup lookup(env_, client_type_);
    StackReader stacks;
    if (!stacks.bind(env_, lookup, modern, selected->inventory)) {
        return hotbar;
    }
    WeaponDamage damage;
    damage.bind(env_, lookup, modern);
    EnchantmentLevel sharpness(modern, Enchantment::sharpness);
    for (std::size_t index = 0; index < hotbar.size(); ++index) {
        const auto slot = stacks.read(env_, selected->inventory, static_cast<jint>(index));
        if (!slot) {
            continue;
        }
        if (damage.accepts(env_, slot->item)) {
            hotbar[index] = BlockingAxeWeapon{
                damage.read(env_, slot->item), sharpness.read(env_, lookup, world_, slot->stack),
            };
        }
        env_->DeleteLocalRef(slot->item);
        env_->DeleteLocalRef(slot->stack);
    }
    return hotbar;
}

std::optional<BlockingAxeToolBar> BlockingAxeSelectionInputs::tools() {
    if (!env_ || !client_ || !client_type_ || !world_ || env_->ExceptionCheck()) {
        return std::nullopt;
    }
    const auto result = read_crosshair_hit(env_, version_, client_type_, client_).value_or(nullptr);
    if (!result) {
        return std::nullopt;
    }
    const auto selected = inventory();
    if (!selected) {
        env_->DeleteLocalRef(result);
        return std::nullopt;
    }
    const LocalFrame refs(env_, 24);
    if (!refs) {
        env_->DeleteLocalRef(result);
        return std::nullopt;
    }
    const bool modern = version_ == GameVersion::modern;
    const JniClassLookup lookup(env_, client_type_);
    const auto material = tool_material(env_, lookup, version_, world_, result);
    env_->DeleteLocalRef(result);
    if (!material) {
        return std::nullopt;
    }
    const auto stack_type = lookup.find(modern ? "cwq" : "zx");
    const auto& profile = modern ? modern_inventory : legacy_inventory;
    const auto get_speed = stack_type ? get_method(env_, stack_type, "a", profile.speed_signature) : nullptr;
    StackReader stacks;
    if (!get_speed || !stacks.bind(env_, lookup, modern, selected->inventory)) {
        return std::nullopt;
    }
    BlockingAxeToolBar hotbar{};
    EnchantmentLevel efficiency(modern, Enchantment::efficiency);
    for (std::size_t index = 0; index < hotbar.size(); ++index) {
        const auto slot = stacks.read(env_, selected->inventory, static_cast<jint>(index));
        if (!slot) {
            continue;
        }
        const auto speed = env_->CallFloatMethod(slot->stack, get_speed, material);
        if (!clear_jni_error(env_)) {
            hotbar[index] = BlockingAxeTool{
                speed, speed > 1.f ? efficiency.read(env_, lookup, world_, slot->stack) : 0,
            };
        }
        env_->DeleteLocalRef(slot->item);
        env_->DeleteLocalRef(slot->stack);
    }
    return hotbar;
}

}
