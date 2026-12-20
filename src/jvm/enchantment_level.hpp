#pragma once

#include <jni.h>

namespace opendrip {

class JniClassLookup;

enum class Enchantment : jint {
    protection = 0, sharpness = 16, knockback = 19, fire_aspect = 20,
    efficiency = 32, unbreaking = 34, power = 48, punch = 49, flame = 50,
};

// The reader is valid within the enclosing JNI local frame.
class EnchantmentLevel {
public:
    EnchantmentLevel(bool modern, Enchantment type) : modern_(modern), type_(type) {}
    void prepare(JNIEnv* env, const JniClassLookup& lookup, jobject world);
    jint read(JNIEnv* env, const JniClassLookup& lookup, jobject world, jobject stack);

private:
    void bind(JNIEnv* env, const JniClassLookup& lookup, jobject world);

    bool modern_;
    Enchantment type_;
    bool bound_ = false;
    jclass helper_ = nullptr;
    jobject registry_key_ = nullptr, enchantment_key_ = nullptr;
    jmethodID level_ = nullptr, holder_lookup_ = nullptr, find_holder_ = nullptr, unwrap_ = nullptr;
};

}
