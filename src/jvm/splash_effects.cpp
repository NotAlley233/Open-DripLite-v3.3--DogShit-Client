#include "host_names.hpp"
#include "splash_effects.hpp"

namespace opendrip {
namespace {

constexpr jint splash_metadata_mask = 1 << 14;

}

bool SplashEffects::bind(JNIEnv* env, const JniClassLookup& lookup, jclass stack_class, bool legacy) {
    splash_item_ = lookup.find(legacy ? "aai" : "cyb");
    if (!splash_item_) {
        return false;
    }

    if (legacy) {
        metadata_ = checked_jni(env, host_get_method_id(env, stack_class, "i", "()I"));
        effects_ = checked_jni(env, host_get_method_id(env, splash_item_, "h", "(Lzx;)Ljava/util/List;"));
        if (!metadata_ || !effects_) {
            return false;
        }
    } else {
        const auto components_class = lookup.find("kv");
        contents_type_ = lookup.find("cyp");
        if (!components_class || !contents_type_) {
            return false;
        }
        const auto contents_key = checked_jni(
            env, host_get_static_field_id(env, components_class, "Q", "Lku;"));
        if (!contents_key) {
            return false;
        }
        contents_key_ = checked_jni(env, env->GetStaticObjectField(components_class, contents_key));
        contents_ = checked_jni(
            env, host_get_method_id(env, stack_class, "a", "(Lku;)Ljava/lang/Object;"));
        effects_ = checked_jni(
            env, host_get_method_id(env, contents_type_, "a", "()Ljava/lang/Iterable;"));
        if (!contents_key_ || !contents_ || !effects_) {
            return false;
        }
    }

    effect_type_ = lookup.find(legacy ? "pf" : "btr");
    const auto iterable_type = checked_jni(env, host_find_class(env, "java/lang/Iterable"));
    const auto iterator_type = checked_jni(env, host_find_class(env, "java/util/Iterator"));
    if (!effect_type_ || !iterable_type || !iterator_type) {
        return false;
    }
    effect_name_ = checked_jni(
        env, host_get_method_id(env, effect_type_, legacy ? "g" : "i", "()Ljava/lang/String;"));
    iterator_ = checked_jni(
        env, host_get_method_id(env, iterable_type, "iterator", "()Ljava/util/Iterator;"));
    has_next_ = checked_jni(env, host_get_method_id(env, iterator_type, "hasNext", "()Z"));
    next_ = checked_jni(env, host_get_method_id(env, iterator_type, "next", "()Ljava/lang/Object;"));
    return effect_name_ && iterator_ && has_next_ && next_;
}

std::optional<bool> SplashEffects::matches(JNIEnv* env, jobject stack, jobject item, std::string_view substring) const {
    if (!env->IsInstanceOf(item, splash_item_)) {
        return false;
    }

    jobject effects;
    if (metadata_) {
        const jint metadata = env->CallIntMethod(stack, metadata_);
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        if (!(metadata & splash_metadata_mask)) {
            return false;
        }
        effects = env->CallObjectMethod(item, effects_, stack);
    } else {
        const auto contents = env->CallObjectMethod(stack, contents_, contents_key_);
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        if (!contents) {
            return false;
        }
        if (!env->IsInstanceOf(contents, contents_type_)) {
            return std::nullopt;
        }
        effects = env->CallObjectMethod(contents, effects_);
    }
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!effects) {
        return false;
    }

    const auto iterator = checked_jni(env, env->CallObjectMethod(effects, iterator_));
    if (!iterator) {
        return std::nullopt;
    }
    for (;;) {
        const auto more = env->CallBooleanMethod(iterator, has_next_);
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        if (!more) {
            return false;
        }
        const auto effect = checked_jni(env, env->CallObjectMethod(iterator, next_));
        if (!effect || !env->IsInstanceOf(effect, effect_type_)) {
            return std::nullopt;
        }
        const auto name = static_cast<jstring>(
            checked_jni(env, env->CallObjectMethod(effect, effect_name_)));
        if (!name) {
            return std::nullopt;
        }
        const auto characters = checked_jni(env, env->GetStringUTFChars(name, nullptr));
        if (!characters) {
            return std::nullopt;
        }
        const bool found = std::string_view(characters).find(substring) != std::string_view::npos;
        env->ReleaseStringUTFChars(name, characters);
        env->DeleteLocalRef(name);
        env->DeleteLocalRef(effect);
        if (found) {
            return true;
        }
    }
}

}
