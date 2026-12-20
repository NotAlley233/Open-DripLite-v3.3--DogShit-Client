#pragma once

#include "jni_objects.hpp"

#include <optional>
#include <string_view>

namespace opendrip {

// The binding references belong to the caller's JNI local frame.
class SplashEffects {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, jclass stack_class, bool legacy);
    std::optional<bool> matches(JNIEnv* env, jobject stack, jobject item, std::string_view substring) const;

private:
    jclass splash_item_ = nullptr;
    jclass contents_type_ = nullptr;
    jclass effect_type_ = nullptr;
    jobject contents_key_ = nullptr;
    jmethodID metadata_ = nullptr;
    jmethodID contents_ = nullptr;
    jmethodID effects_ = nullptr;
    jmethodID effect_name_ = nullptr;
    jmethodID iterator_ = nullptr;
    jmethodID has_next_ = nullptr;
    jmethodID next_ = nullptr;
};

}
