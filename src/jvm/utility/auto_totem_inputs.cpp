#include "../host_names.hpp"
#include "auto_totem_inputs.hpp"

#include "auto_soup_inputs.hpp"
#include "../world_entities.hpp"

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

constexpr int32_t no_slot = -1;
constexpr jint main_inventory_size = 36;
constexpr jint offhand_button = 40;
constexpr jint totem_id = 1215;

bool is_inventory_screen(JNIEnv* env, const JniClassLookup& lookup, jobject screen) {
    const auto type = screen ? lookup.find("fwc") : nullptr;
    return type && env->IsInstanceOf(screen, type);
}

class ItemRegistry {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup) {
        stack_type_ = lookup.find("cwq");
        item_type_ = lookup.find("cwm");
        if (!stack_type_ || !item_type_) {
            return false;
        }
        get_item_ = get_method(env, stack_type_, "h", "()Lcwm;");
        get_id_ = checked_jni(env, host_get_static_method_id(env, item_type_, "a", "(Lcwm;)I"));
        return get_item_ && get_id_;
    }

    OffhandTotemStack classify(JNIEnv* env, jobject stack) const {
        if (!stack || !env->IsInstanceOf(stack, stack_type_)) {
            return OffhandTotemStack::unavailable;
        }
        const auto item = env->CallObjectMethod(stack, get_item_);
        if (clear_jni_error(env)) {
            return OffhandTotemStack::unavailable;
        }
        if (!item) {
            return OffhandTotemStack::empty;
        }
        const auto id = env->CallStaticIntMethod(item_type_, get_id_, item);
        if (clear_jni_error(env)) {
            return OffhandTotemStack::unavailable;
        }
        if (id == 0) {
            return OffhandTotemStack::empty;
        }
        return id == totem_id ? OffhandTotemStack::totem : OffhandTotemStack::other;
    }

private:
    jclass stack_type_ = nullptr, item_type_ = nullptr;
    jmethodID get_item_ = nullptr, get_id_ = nullptr;
};

class MenuItems {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, jobject screen) {
        const auto screen_type = lookup.find("fvb");
        const auto menu_type = lookup.find("csd");
        const auto nonnull_list = lookup.find("ka");
        const auto list_type = checked_jni(env, host_find_class(env, "java/util/List"));
        if (!screen_type || !menu_type || !nonnull_list || !list_type || !env->IsInstanceOf(screen, screen_type)) {
            return false;
        }
        const auto menu = get_field(env, screen_type, "z", "Lcsd;");
        menu_ = menu ? checked_jni(env, env->GetObjectField(screen, menu)) : nullptr;
        get_items_ = get_method(env, menu_type, "c", "()Lka;");
        delegate_ = get_field(env, nonnull_list, "a", "Ljava/util/List;");
        to_array_ = get_method(env, list_type, "toArray", "()[Ljava/lang/Object;");
        return menu_ && get_items_ && delegate_ && to_array_;
    }

    jobjectArray snapshot(JNIEnv* env) const {
        const auto items = checked_jni(env, env->CallObjectMethod(menu_, get_items_));
        const auto list = items ? checked_jni(env, env->GetObjectField(items, delegate_)) : nullptr;
        return list ? static_cast<jobjectArray>(checked_jni(env, env->CallObjectMethod(list, to_array_))) : nullptr;
    }

private:
    jobject menu_ = nullptr;
    jmethodID get_items_ = nullptr, to_array_ = nullptr;
    jfieldID delegate_ = nullptr;
};

}

OffhandTotemInputs::OffhandTotemInputs(JNIEnv* env, jclass client_type, jobject client, jobject player, jobject screen)
    : env_(env), client_type_(client_type), client_(client), player_(player), screen_(screen) {}

bool OffhandTotemInputs::ready() const {
    return env_ && client_type_ && client_ && player_ && !env_->ExceptionCheck();
}

bool OffhandTotemInputs::inventory_screen() const {
    if (!ready() || !screen_) {
        return false;
    }
    const LocalFrame refs(env_, 4);
    return refs && is_inventory_screen(env_, JniClassLookup(env_, client_type_), screen_);
}

std::optional<float> OffhandTotemInputs::current_health() const {
    if (!ready()) {
        return std::nullopt;
    }
    return MushroomStewInputs(env_, GameVersion::modern, client_type_, player_).current_health();
}

std::optional<float> OffhandTotemInputs::maximum_health() const {
    if (!ready()) {
        return std::nullopt;
    }
    return MushroomStewInputs(env_, GameVersion::modern, client_type_, player_).maximum_health();
}

bool OffhandTotemInputs::has_effect(const char* holder_field) const {
    if (!ready()) {
        return false;
    }
    const LocalFrame refs(env_, 7);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto living = lookup.find("bvi");
    const auto effects = lookup.find("btt");
    if (!living || !effects || !env_->IsInstanceOf(player_, living)) {
        return false;
    }
    const auto has_effect = get_method(env_, living, "b", "(Ljr;)Z");
    const auto field = checked_jni(env_, host_get_static_field_id(env_, effects, holder_field, "Ljr;"));
    const auto effect = field ? checked_jni(env_, env_->GetStaticObjectField(effects, field)) : nullptr;
    const bool active = has_effect && effect && env_->CallBooleanMethod(player_, has_effect, effect) != JNI_FALSE;
    return !clear_jni_error(env_) && active;
}

bool OffhandTotemInputs::fire_resistance() const {
    return has_effect("l");
}

bool OffhandTotemInputs::regeneration() const {
    return has_effect("j");
}

OffhandTotemStack OffhandTotemInputs::offhand() {
    if (!ready()) {
        return OffhandTotemStack::unavailable;
    }
    LocalFrame refs(env_, 9);
    if (!refs) {
        return OffhandTotemStack::unavailable;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto living = lookup.find("bvi");
    ItemRegistry items;
    if (!living || !env_->IsInstanceOf(player_, living) || !items.bind(env_, lookup)) {
        return OffhandTotemStack::unavailable;
    }
    const auto offhand = get_method(env_, living, "fa", "()Lcwq;");
    const auto stack = offhand ? checked_jni(env_, env_->CallObjectMethod(player_, offhand)) : nullptr;
    const auto kind = items.classify(env_, stack);
    offhand_stack_ = refs.keep(stack);
    return offhand_stack_ ? kind : OffhandTotemStack::unavailable;
}

bool OffhandTotemInputs::offhand_empty() const {
    const LocalFrame refs(env_, 9);
    ItemRegistry items;
    if (!refs || !items.bind(env_, JniClassLookup(env_, client_type_))) {
        return true;
    }
    const auto kind = items.classify(env_, offhand_stack_);
    return kind == OffhandTotemStack::empty || kind == OffhandTotemStack::unavailable;
}

bool OffhandTotemInputs::inventory_has_totem() const {
    if (!ready()) {
        return false;
    }
    const LocalFrame refs(env_, 12);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto player = lookup.find("coy");
    const auto inventory_type = lookup.find("cox");
    ItemRegistry items;
    if (!player || !inventory_type || !env_->IsInstanceOf(player_, player) || !items.bind(env_, lookup)) {
        return false;
    }
    const auto inventory_field = get_field(env_, player, "g", "Lcox;");
    const auto inventory = inventory_field ? checked_jni(env_, env_->GetObjectField(player_, inventory_field)) : nullptr;
    const auto stack_at = get_method(env_, inventory_type, "a", "(I)Lcwq;");
    if (!inventory || !stack_at) {
        return false;
    }
    for (jint slot = 0; slot < main_inventory_size; ++slot) {
        const LocalFrame slot_refs(env_, 2);
        if (!slot_refs) {
            return false;
        }
        const auto stack = checked_jni(env_, env_->CallObjectMethod(inventory, stack_at, slot));
        if (items.classify(env_, stack) == OffhandTotemStack::totem) {
            return true;
        }
    }
    return false;
}

int32_t OffhandTotemInputs::menu_totem_slot() const {
    if (!ready() || !screen_) {
        return no_slot;
    }
    const LocalFrame refs(env_, 16);
    if (!refs) {
        return no_slot;
    }
    const JniClassLookup lookup(env_, client_type_);
    MenuItems menu;
    ItemRegistry items;
    if (!menu.bind(env_, lookup, screen_) || !items.bind(env_, lookup)) {
        return no_slot;
    }
    const auto first = menu.snapshot(env_);
    if (!first) {
        return no_slot;
    }
    const auto count = env_->GetArrayLength(first);
    if (clear_jni_error(env_)) {
        return no_slot;
    }
    for (jsize slot = 0; slot < count; ++slot) {
        const LocalFrame slot_refs(env_, 6);
        if (!slot_refs) {
            return no_slot;
        }
        // The native count and each indexed read obtain their own menu contents.
        const auto contents = menu.snapshot(env_);
        const auto stack = contents ? checked_jni(env_, env_->GetObjectArrayElement(contents, slot)) : nullptr;
        if (items.classify(env_, stack) == OffhandTotemStack::totem) {
            return slot;
        }
    }
    return no_slot;
}

bool OffhandTotemInputs::swap_with_offhand(int32_t slot) const {
    if (!ready() || !screen_) {
        return false;
    }
    const LocalFrame refs(env_, 8);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto screen_type = lookup.find("fvb");
    const auto click_type = lookup.find("cso");
    if (!screen_type || !click_type || !env_->IsInstanceOf(screen_, screen_type)) {
        return false;
    }
    const auto click = get_method(env_, screen_type, "a", "(Lcua;IILcso;)V");
    const auto field = checked_jni(env_, host_get_static_field_id(env_, click_type, "c", "Lcso;"));
    const auto swap = field ? checked_jni(env_, env_->GetStaticObjectField(click_type, field)) : nullptr;
    if (!click || !swap) {
        return false;
    }
    env_->CallVoidMethod(screen_, click, static_cast<jobject>(nullptr), static_cast<jint>(slot), offhand_button, swap);
    return !clear_jni_error(env_);
}

} // namespace opendrip
