#include "../host_names.hpp"
#include "bridge_assist_inputs.hpp"

#include "../../modules/utility/block_in_inventory.hpp"
#include "../../modules/utility/block_in_targets.hpp"
#include "../world_entities.hpp"

namespace opendrip {
namespace {

using namespace world_entities;

Module13MainHand classify_modern_main_hand(JNIEnv* env, const JniClassLookup& lookup, jclass item_type,
                                           jobject item, jint id) {
    if (module39_excludes_offhand_id(Module39InventoryVersion::modern, id)) {
        return Module13MainHand::SuppressOffhand;
    }
    const auto potion = lookup.find("cxk");
    const auto armor = lookup.find("cup");
    const auto splash = lookup.find("cyb");
    if (!potion || !armor || !splash || env->IsInstanceOf(item, potion) ||
        env->IsInstanceOf(item, armor) || env->IsInstanceOf(item, splash)) {
        return Module13MainHand::SuppressOffhand;
    }
    const auto component_map = lookup.find("kr");
    const auto registry = lookup.find("kv");
    const auto components = get_method(env, item_type, "g", "()Lkr;");
    const auto read_component = component_map ? get_method(env, component_map, "a", "(Lku;)Ljava/lang/Object;") : nullptr;
    const auto food_key = get_static_object(env, registry, "w", "Lku;");
    if (!components || !read_component || !food_key) {
        return Module13MainHand::SuppressOffhand;
    }
    const auto defaults = env->CallObjectMethod(item, components);
    if (clear_jni_error(env)) {
        return Module13MainHand::SuppressOffhand;
    }
    const auto food = defaults ? env->CallObjectMethod(defaults, read_component, food_key) : nullptr;
    return clear_jni_error(env) || food ? Module13MainHand::SuppressOffhand : Module13MainHand::Other;
}

bool read_horizontal_velocity(JNIEnv* env, const JniClassLookup& lookup, bool modern,
                              const EntityProfile& profile, jclass entity_type, jobject player,
                              Module13Geometry& geometry) {
    auto owner = player;
    auto type = entity_type;
    if (modern) {
        const auto velocity = get_field(env, entity_type, "az", profile.position_descriptor);
        type = lookup.find(profile.position_type);
        owner = velocity ? checked_jni(env, env->GetObjectField(player, velocity)) : nullptr;
        if (!owner || !type) {
            return false;
        }
    }
    const auto x = get_field(env, type, modern ? profile.current[0] : "v", "D");
    const auto z = get_field(env, type, modern ? profile.current[2] : "x", "D");
    if (!x || !z) {
        return false;
    }
    geometry.velocity_x = static_cast<float>(env->GetDoubleField(owner, x));
    if (clear_jni_error(env)) {
        return false;
    }
    geometry.velocity_z = static_cast<float>(env->GetDoubleField(owner, z));
    return !clear_jni_error(env);
}

std::uint64_t read_world_description(JNIEnv* env, jobject block, jmethodID method) {
    // The block bridge uses the same key for an unavailable description and the suffix "empty".
    constexpr std::uint64_t unavailable = 0xc25d1cdb18a7beeeull;
    constexpr jsize prefix_length = 16;
    const auto description = static_cast<jstring>(checked_jni(env, env->CallObjectMethod(block, method)));
    if (!description) {
        return unavailable;
    }
    const auto length = env->GetStringLength(description);
    const auto units = checked_jni(env, env->GetStringChars(description, nullptr));
    if (!units) {
        return unavailable;
    }
    std::uint64_t key = 0x811c9dc5u;
    for (jsize index = length >= prefix_length ? prefix_length : 0; index < length; ++index) {
        key = (key ^ units[index]) * 0x1000193u;
    }
    env->ReleaseStringChars(description, units);
    return key;
}

}

Module13Inputs::Module13Inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player, jobject world)
    : env_(env), version_(version), client_type_(client_type), player_(player), world_(world),
      modern_(version == GameVersion::modern) {}

bool Module13Inputs::read_pitch(Module13Frame& frame) {
    if (!player_ || !env_ || !client_type_ || env_->ExceptionCheck()) {
        return false;
    }
    const LocalFrame refs(env_, 4);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto entity = lookup.find(entity_profile(version_).entity_type);
    const auto pitch = entity ? get_field(env_, entity, modern_ ? "aB" : "z", "F") : nullptr;
    if (!pitch) {
        return false;
    }
    frame.pitch = env_->GetFloatField(player_, pitch);
    return !clear_jni_error(env_);
}

bool Module13Inputs::read_on_ground(Module13Frame& frame) {
    if (!player_ || !env_ || !client_type_ || env_->ExceptionCheck()) {
        return false;
    }
    const LocalFrame refs(env_, 4);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto entity = lookup.find(entity_profile(version_).entity_type);
    const auto ground = entity ? get_field(env_, entity, modern_ ? "aD" : "C", "Z") : nullptr;
    if (!ground) {
        return false;
    }
    frame.on_ground = env_->GetBooleanField(player_, ground) != JNI_FALSE;
    return !clear_jni_error(env_);
}

Module13MainHand Module13Inputs::main_hand() {
    if (!player_ || !env_ || !client_type_ || env_->ExceptionCheck()) {
        return Module13MainHand::SuppressOffhand;
    }
    const LocalFrame refs(env_, 18);
    if (!refs) {
        return Module13MainHand::SuppressOffhand;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto player_type = lookup.find(modern_ ? "coy" : "wn");
    const auto inventory_type = lookup.find(modern_ ? "cox" : "wm");
    const auto stack_type = lookup.find(modern_ ? "cwq" : "zx");
    const auto item_type = lookup.find(modern_ ? "cwm" : "zw");
    const auto block_item_type = lookup.find(modern_ ? "cuw" : "yo");
    if (!player_type || !inventory_type || !stack_type || !item_type || !block_item_type) {
        return Module13MainHand::SuppressOffhand;
    }
    const auto inventory_field = get_field(env_, player_type, modern_ ? "g" : "bi", modern_ ? "Lcox;" : "Lwm;");
    const auto selected = get_field(env_, inventory_type, modern_ ? "j" : "c", "I");
    const auto read_slot = get_method(env_, inventory_type, "a", modern_ ? "(I)Lcwq;" : "(I)Lzx;");
    const auto read_item = get_method(env_, stack_type, modern_ ? "h" : "b", modern_ ? "()Lcwm;" : "()Lzw;");
    const auto read_id = checked_jni(env_, host_get_static_method_id(env_, item_type, modern_ ? "a" : "b",
                                                                  modern_ ? "(Lcwm;)I" : "(Lzw;)I"));
    if (!inventory_field || !selected || !read_slot || !read_item || !read_id) {
        return Module13MainHand::SuppressOffhand;
    }
    const auto inventory = env_->GetObjectField(player_, inventory_field);
    if (clear_jni_error(env_)) {
        return Module13MainHand::SuppressOffhand;
    }
    const auto index = inventory ? env_->GetIntField(inventory, selected) : -1;
    if (clear_jni_error(env_)) {
        return Module13MainHand::SuppressOffhand;
    }
    const auto stack = index >= 0 && index < 36 ? env_->CallObjectMethod(inventory, read_slot, index) : nullptr;
    if (clear_jni_error(env_)) {
        return Module13MainHand::SuppressOffhand;
    }
    const auto item = stack ? env_->CallObjectMethod(stack, read_item) : nullptr;
    if (clear_jni_error(env_)) {
        return Module13MainHand::SuppressOffhand;
    }
    const auto id = item ? env_->CallStaticIntMethod(item_type, read_id, item) : 0;
    if (clear_jni_error(env_)) {
        return Module13MainHand::SuppressOffhand;
    }
    if (id == 0) {
        return Module13MainHand::Other;
    }
    if (env_->IsInstanceOf(item, block_item_type)) {
        return Module13MainHand::Block;
    }
    return modern_ ? classify_modern_main_hand(env_, lookup, item_type, item, id) : Module13MainHand::Other;
}

bool Module13Inputs::offhand_block() {
    if (!modern_ || !player_ || !env_ || !client_type_ || env_->ExceptionCheck()) {
        return false;
    }
    const LocalFrame refs(env_, 8);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto living = lookup.find("bvi");
    const auto stack_type = lookup.find("cwq");
    const auto block_item = lookup.find("cuw");
    if (!living || !stack_type || !block_item) {
        return false;
    }
    const auto offhand = get_method(env_, living, "fa", "()Lcwq;");
    const auto read_item = get_method(env_, stack_type, "h", "()Lcwm;");
    if (!offhand || !read_item) {
        return false;
    }
    const auto stack = checked_jni(env_, env_->CallObjectMethod(player_, offhand));
    const auto item = stack ? checked_jni(env_, env_->CallObjectMethod(stack, read_item)) : nullptr;
    return item && env_->IsInstanceOf(item, block_item);
}

bool Module13Inputs::geometry(bool needs_movement_speed, Module13Geometry& geometry) {
    if (!player_ || !env_ || !client_type_ || env_->ExceptionCheck()) {
        return false;
    }
    const LocalFrame refs(env_, 12);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto& profile = entity_profile(version_);
    const auto entity = lookup.find(profile.entity_type);
    const auto bounds_type = lookup.find(modern_ ? "faw" : "aug");
    if (!entity || !bounds_type) {
        return false;
    }
    const auto sneaking = get_method(env_, entity, modern_ ? "ci" : "av", "()Z");
    const auto yaw = get_field(env_, entity, modern_ ? "aA" : "y", "F");
    const auto bounds_field = get_field(env_, entity, modern_ ? "aC" : "f", modern_ ? "Lfaw;" : "Laug;");
    const auto bounds_min_y = get_field(env_, bounds_type, "b", "D");
    if (!sneaking || !yaw || !bounds_field || !bounds_min_y) {
        return false;
    }

    Module13Geometry result;
    result.sneaking = env_->CallBooleanMethod(player_, sneaking) != JNI_FALSE;
    if (clear_jni_error(env_)) {
        return false;
    }
    if (needs_movement_speed) {
        const auto living = lookup.find(modern_ ? "bvi" : "pr");
        const auto speed = living ? get_method(env_, living, modern_ ? "fp" : "bI", "()F") : nullptr;
        if (!speed) {
            return false;
        }
        result.movement_speed = env_->CallFloatMethod(player_, speed);
        if (clear_jni_error(env_)) {
            return false;
        }
    }
    result.yaw = env_->GetFloatField(player_, yaw);
    if (clear_jni_error(env_)) {
        return false;
    }
    Coordinates coordinates;
    if (!coordinates.bind_current(env_, lookup, entity, profile) || !coordinates.current(env_, player_, result.position) ||
        !read_horizontal_velocity(env_, lookup, modern_, profile, entity, player_, result)) {
        return false;
    }
    const auto bounds = checked_jni(env_, env_->GetObjectField(player_, bounds_field));
    if (!bounds) {
        return false;
    }
    result.bounds_min_y = env_->GetDoubleField(bounds, bounds_min_y);
    if (clear_jni_error(env_)) {
        return false;
    }
    geometry = result;
    return true;
}

bool Module13Inputs::bind_world() {
    const JniClassLookup lookup(env_, client_type_);
    const auto world_type = checked_jni(env_, env_->GetObjectClass(world_));
    const auto state_type = lookup.find(modern_ ? "dwy" : "alz");
    cell_type_ = lookup.find(modern_ ? "ji" : "cj");
    block_type_ = lookup.find(modern_ ? "djn" : "afh");
    if (!world_type || !state_type || !cell_type_ || !block_type_) {
        return false;
    }
    cell_constructor_ = get_method(env_, cell_type_, "<init>", "(III)V");
    world_state_ = get_method(env_, world_type, modern_ ? "a_" : "p", modern_ ? "(Lji;)Ldwy;" : "(Lcj;)Lalz;");
    state_block_ = get_method(env_, state_type, modern_ ? "b" : "c", modern_ ? "()Ldjn;" : "()Lafh;");
    block_key_ = modern_ ? get_method(env_, block_type_, "v", "()Ljava/lang/String;")
                         : checked_jni(env_, host_get_static_method_id(env_, block_type_, "a", "(Lafh;)I"));
    return cell_constructor_ && world_state_ && state_block_ && block_key_;
}

std::optional<bool> Module13Inputs::block_is_air(int32_t x, int32_t y, int32_t z) {
    if (!world_ || !env_ || !client_type_ || env_->ExceptionCheck()) {
        return std::nullopt;
    }
    if (!world_bound_.has_value()) {
        world_bound_ = bind_world();
    }
    if (!*world_bound_) {
        return std::nullopt;
    }
    const LocalFrame refs(env_, 4);
    if (!refs) {
        return std::nullopt;
    }
    const auto cell = checked_jni(env_, env_->NewObject(cell_type_, cell_constructor_, x, y, z));
    const auto state = cell ? checked_jni(env_, env_->CallObjectMethod(world_, world_state_, cell)) : nullptr;
    const auto block = state ? checked_jni(env_, env_->CallObjectMethod(state, state_block_)) : nullptr;
    if (!block) {
        return std::nullopt;
    }
    if (modern_) {
        return module39_empty_block(true, read_world_description(env_, block, block_key_));
    }
    const auto id = env_->CallStaticIntMethod(block_type_, block_key_, block);
    return clear_jni_error(env_) ? std::nullopt : std::optional<bool>{id == 0};
}

}
