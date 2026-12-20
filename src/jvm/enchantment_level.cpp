#include "host_names.hpp"
#include "enchantment_level.hpp"

#include "world_entities.hpp"

#include <algorithm>

namespace opendrip {
namespace {

using world_entities::get_method;

const char* modern_key(Enchantment type) {
    switch (type) {
        case Enchantment::protection: return "a";
        case Enchantment::sharpness: return "n";
        case Enchantment::knockback: return "q";
        case Enchantment::fire_aspect: return "r";
        case Enchantment::efficiency: return "u";
        case Enchantment::unbreaking: return "w";
        case Enchantment::power: return "y";
        case Enchantment::punch: return "z";
        case Enchantment::flame: return "A";
    }
    return nullptr;
}

jobject key(JNIEnv* env, const JniClassLookup& lookup, const char* owner, const char* name) {
    const auto type = lookup.find(owner);
    const auto field = type && name ? checked_jni(env, host_get_static_field_id(env, type, name, "Laku;")) : nullptr;
    return field ? checked_jni(env, env->GetStaticObjectField(type, field)) : nullptr;
}

}

void EnchantmentLevel::bind(JNIEnv* env, const JniClassLookup& lookup, jobject world) {
    helper_ = lookup.find(modern_ ? "ddc" : "ack");
    if (!helper_) {
        return;
    }
    level_ = checked_jni(env, host_get_static_method_id(env, helper_, "a", modern_ ? "(Ljr;Lcwq;)I" : "(ILzx;)I"));
    if (!modern_ || !world || !level_) {
        return;
    }
    registry_key_ = key(env, lookup, "mc", "aO");
    enchantment_key_ = key(env, lookup, "ddf", modern_key(type_));
    const auto world_type = checked_jni(env, env->GetObjectClass(world));
    const auto holders = lookup.find("jt");
    const auto optional = checked_jni(env, host_find_class(env, "java/util/Optional"));
    holder_lookup_ = world_type ? get_method(env, world_type, "a", "(Laku;)Ljt;") : nullptr;
    find_holder_ = holders ? get_method(env, holders, "a", "(Laku;)Ljava/util/Optional;") : nullptr;
    unwrap_ = optional ? get_method(env, optional, "get", "()Ljava/lang/Object;") : nullptr;
}

void EnchantmentLevel::prepare(JNIEnv* env, const JniClassLookup& lookup, jobject world) {
    if (!bound_) {
        bind(env, lookup, world);
        bound_ = true;
    }
}

jint EnchantmentLevel::read(JNIEnv* env, const JniClassLookup& lookup, jobject world, jobject stack) {
    prepare(env, lookup, world);
    if (!level_) {
        return 0;
    }
    if (!modern_) {
        const auto level = env->CallStaticIntMethod(helper_, level_, static_cast<jint>(type_), stack);
        return clear_jni_error(env) ? 0 : std::clamp(level, 0, 99);
    }
    if (!registry_key_ || !enchantment_key_ || !holder_lookup_ || !find_holder_ || !unwrap_) {
        return 0;
    }
    const LocalFrame refs(env, 3);
    if (!refs) {
        return 0;
    }
    const auto holders = checked_jni(env, env->CallObjectMethod(world, holder_lookup_, registry_key_));
    const auto value = holders ? checked_jni(env, env->CallObjectMethod(holders, find_holder_, enchantment_key_)) : nullptr;
    const auto holder = value ? checked_jni(env, env->CallObjectMethod(value, unwrap_)) : nullptr;
    if (!holder) {
        return 0;
    }
    const auto level = env->CallStaticIntMethod(helper_, level_, holder, stack);
    return clear_jni_error(env) ? 0 : std::clamp(level, 0, 99);
}

}
