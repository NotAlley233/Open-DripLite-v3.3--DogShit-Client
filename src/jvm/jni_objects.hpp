#pragma once

#include <jni.h>

#include <cstring>

#include "host_names.hpp"

namespace opendrip {

bool clear_jni_error(JNIEnv* env);

template <typename Reference>
Reference checked_jni(JNIEnv* env, Reference reference) {
    return clear_jni_error(env) ? nullptr : reference;
}

class LocalFrame {
public:
    explicit LocalFrame(JNIEnv* env, jint capacity = 12) : env_(env), pushed_(env->PushLocalFrame(capacity) == JNI_OK) {
        if (!pushed_) {
            clear_jni_error(env);
        }
    }

    ~LocalFrame() {
        if (pushed_) {
            env_->PopLocalFrame(nullptr);
        }
    }

    LocalFrame(const LocalFrame&) = delete;
    LocalFrame& operator=(const LocalFrame&) = delete;
    explicit operator bool() const { return pushed_; }

    jobject keep(jobject reference) {
        if (!pushed_) {
            return nullptr;
        }
        pushed_ = false;
        return checked_jni(env_, env_->PopLocalFrame(reference));
    }

private:
    JNIEnv* env_;
    bool pushed_;
};

class JniClassLookup {
public:
    JniClassLookup(JNIEnv* env, jclass owner) : env_(env) {
        type_ = checked_jni(env, env->GetObjectClass(owner));
        if (!type_) {
            return;
        }
        const auto get_loader = checked_jni(env, host_get_method_id(env, type_, "getClassLoader", "()Ljava/lang/ClassLoader;"));
        if (!get_loader) {
            return;
        }
        loader_ = env->CallObjectMethod(owner, get_loader);
        if (clear_jni_error(env)) {
            return;
        }
        for_name_ = checked_jni(env, host_get_static_method_id(env, 
            type_, "forName", "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;"));
    }

    jclass find(const char* binary_name) const {
        if (!for_name_) {
            return nullptr;
        }
        const auto mapped = map_class_name(binary_name);
        if (!mapped) {
            return nullptr;
        }
        const auto name = checked_jni(env_, env_->NewStringUTF(mapped));
        if (!name) {
            return nullptr;
        }
        auto type = checked_jni(env_, env_->CallStaticObjectMethod(type_, for_name_, name, JNI_FALSE, loader_));
        env_->DeleteLocalRef(name);
        // Hybrid runtimes may expose a canonical nested class while the outer
        // class uses obfuscated names. Never retry a missing short name
        // from another version, where it can identify an unrelated class.
        if (!type && std::strchr(binary_name, '.') && std::strcmp(binary_name, mapped) != 0) {
            const auto fallback = checked_jni(env_, env_->NewStringUTF(binary_name));
            if (fallback) {
                type = checked_jni(env_, env_->CallStaticObjectMethod(type_, for_name_, fallback, JNI_FALSE, loader_));
                env_->DeleteLocalRef(fallback);
            }
        }
        return static_cast<jclass>(type);
    }

private:
    JNIEnv* env_;
    jclass type_ = nullptr;
    jobject loader_ = nullptr;
    jmethodID for_name_ = nullptr;
};

}
