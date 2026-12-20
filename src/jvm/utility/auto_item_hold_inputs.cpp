#include "../host_names.hpp"
#include "auto_item_hold_inputs.hpp"

#include "auto_item_bucket_inputs.hpp"
#include "../world_entities.hpp"

namespace opendrip {
namespace {

using world_entities::Coordinates;
using world_entities::entity_profile;
using world_entities::get_field;
using world_entities::get_method;

constexpr jint modern_shield_id = 1214;

bool has_selected_sword(JNIEnv* env, const JniClassLookup& lookup, const BlockingAxeInput& inventory) {
    const auto inventory_type = checked_jni(env, env->GetObjectClass(inventory.inventory));
    const auto stack_type = lookup.find("zx");
    const auto sword = lookup.find("aay");
    if (!inventory_type || !stack_type || !sword) {
        return false;
    }
    const auto at = get_method(env, inventory_type, "a", "(I)Lzx;");
    const auto item = get_method(env, stack_type, "b", "()Lzw;");
    const auto stack = at ?
        checked_jni(env, env->CallObjectMethod(inventory.inventory, at, inventory.selected_slot)) : nullptr;
    const auto selected = stack && item ? checked_jni(env, env->CallObjectMethod(stack, item)) : nullptr;
    return selected && env->IsInstanceOf(selected, sword);
}

bool has_offhand_shield(JNIEnv* env, const JniClassLookup& lookup, jobject player) {
    const auto living = lookup.find("bvi");
    const auto stack_type = lookup.find("cwq");
    const auto item_type = lookup.find("cwm");
    if (!living || !stack_type || !item_type || !env->IsInstanceOf(player, living)) {
        return false;
    }
    const auto offhand = get_method(env, living, "fa", "()Lcwq;");
    const auto item = get_method(env, stack_type, "h", "()Lcwm;");
    const auto id = checked_jni(env, host_get_static_method_id(env, item_type, "a", "(Lcwm;)I"));
    const auto stack = offhand ? checked_jni(env, env->CallObjectMethod(player, offhand)) : nullptr;
    const auto held = stack && item ? checked_jni(env, env->CallObjectMethod(stack, item)) : nullptr;
    if (!held || !id) {
        return false;
    }
    const auto registry_id = env->CallStaticIntMethod(item_type, id, held);
    return !clear_jni_error(env) && registry_id == modern_shield_id;
}

}

BlockingAxeHoldInputs::BlockingAxeHoldInputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player)
    : env_(env), version_(version), client_type_(client_type), player_(player) {}

bool BlockingAxeHoldInputs::inventory_available() const {
    if (!inventory_read_) {
        inventory_ = read_blocking_axe_bucket_inventory(env_, version_, client_type_, player_);
        inventory_read_ = true;
    }
    return inventory_.has_value();
}

BlockingAxeHoldQueries BlockingAxeHoldInputs::queries() {
    return {
        this,
        [](void* context) { return static_cast<const BlockingAxeHoldInputs*>(context)->eligible(); },
        [](void* context) { return static_cast<const BlockingAxeHoldInputs*>(context)->ages(); },
        [](void* context) { return static_cast<const BlockingAxeHoldInputs*>(context)->aim(); },
    };
}

bool BlockingAxeHoldInputs::eligible() const {
    if (!env_ || !client_type_ || !player_ || env_->ExceptionCheck()) {
        return false;
    }
    const bool modern = version_ == GameVersion::modern;
    if (!modern && !inventory_available()) {
        return false;
    }
    const LocalFrame refs(env_, 8);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env_, client_type_);
    return modern ? has_offhand_shield(env_, lookup, player_) : has_selected_sword(env_, lookup, *inventory_);
}

std::optional<BlockingAxeHoldAges> BlockingAxeHoldInputs::ages() const {
    if (!env_ || !client_type_ || !player_ || env_->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame refs(env_, 5);
    if (!refs) {
        return std::nullopt;
    }
    const bool modern = version_ == GameVersion::modern;
    const JniClassLookup lookup(env_, client_type_);
    const auto entity = lookup.find(entity_profile(version_).entity_type);
    const auto living = lookup.find(modern ? "bvi" : "pr");
    if (!entity || !living || !env_->IsInstanceOf(player_, living)) {
        return std::nullopt;
    }
    const auto age = get_field(env_, entity, modern ? "af" : "W", "I");
    const auto last_attack = get_field(env_, living, modern ? "cc" : "bl", "I");
    if (!age || !last_attack) {
        return std::nullopt;
    }
    BlockingAxeHoldAges result;
    result.current = env_->GetIntField(player_, age);
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    result.last_attack = env_->GetIntField(player_, last_attack);
    return clear_jni_error(env_) ? std::nullopt : std::optional{result};
}

std::optional<BlockingAxeHoldAim> BlockingAxeHoldInputs::aim() const {
    if (!env_ || !client_type_ || !player_ || env_->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame refs(env_, 10);
    if (!refs) {
        return std::nullopt;
    }
    const bool modern = version_ == GameVersion::modern;
    const JniClassLookup lookup(env_, client_type_);
    const auto living = lookup.find(modern ? "bvi" : "pr");
    if (!living || !env_->IsInstanceOf(player_, living)) {
        return std::nullopt;
    }
    const auto last_target = get_field(env_, living, modern ? "cb" : "bk", modern ? "Lbvi;" : "Lpr;");
    const auto target = last_target ? checked_jni(env_, env_->GetObjectField(player_, last_target)) : nullptr;
    if (!target) {
        return std::nullopt;
    }
    const auto& profile = entity_profile(version_);
    const auto entity = lookup.find(profile.entity_type);
    if (!entity) {
        return std::nullopt;
    }
    const auto yaw = get_field(env_, entity, modern ? "aA" : "y", "F");
    Coordinates coordinates;
    std::array<double, 3> player_position, target_position;
    if (!yaw || !coordinates.bind_current(env_, lookup, entity, profile) ||
        !coordinates.current(env_, player_, player_position) || !coordinates.current(env_, target, target_position)) {
        return std::nullopt;
    }
    const auto target_yaw = env_->GetFloatField(target, yaw);
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    return BlockingAxeHoldAim{
        player_position[0], player_position[2], target_position[0], target_position[2], target_yaw,
    };
}

}
