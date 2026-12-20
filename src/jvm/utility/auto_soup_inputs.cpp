#include "auto_soup_inputs.hpp"

#include "auto_item_bucket_inputs.hpp"
#include "../world_entities.hpp"

#include <algorithm>

namespace opendrip {
namespace {

using world_entities::get_method;

constexpr int32_t no_slot = -1;
constexpr int32_t last_slot = 8;
constexpr jint legacy_stew_id = 282;
constexpr jint modern_stew_id = 880;

template <typename Match>
int32_t find_hotbar_item(JNIEnv* env, const JniClassLookup& lookup, bool modern, jobject inventory, Match matches) {
    const auto inventory_type = checked_jni(env, env->GetObjectClass(inventory));
    const auto stack_type = lookup.find(modern ? "cwq" : "zx");
    if (!inventory_type || !stack_type) {
        return no_slot;
    }
    const auto at = get_method(env, inventory_type, "a", modern ? "(I)Lcwq;" : "(I)Lzx;");
    const auto get_item = get_method(env, stack_type, modern ? "h" : "b", modern ? "()Lcwm;" : "()Lzw;");
    if (!at || !get_item) {
        return no_slot;
    }
    for (jint index = 0; index <= last_slot; ++index) {
        const LocalFrame refs(env, 2);
        if (!refs) {
            return no_slot;
        }
        const auto stack = checked_jni(env, env->CallObjectMethod(inventory, at, index));
        const auto item = stack ? checked_jni(env, env->CallObjectMethod(stack, get_item)) : nullptr;
        if (item && matches(item)) {
            return index;
        }
    }
    return no_slot;
}

}

MushroomStewInputs::MushroomStewInputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player)
    : env_(env), version_(version), client_type_(client_type), player_(player) {}

std::optional<BlockingAxeInput> MushroomStewInputs::inventory() {
    if (!inventory_read_) {
        inventory_ = read_blocking_axe_bucket_inventory(env_, version_, client_type_, player_);
        inventory_read_ = true;
    }
    return inventory_;
}

bool MushroomStewInputs::inventory_available() {
    return inventory().has_value();
}

int32_t MushroomStewInputs::selected_slot() {
    const auto current = inventory();
    return current ? current->selected_slot : no_slot;
}

bool MushroomStewInputs::select_slot(int32_t slot) {
    const auto current = inventory();
    if (!current || !write_blocking_axe_slot(env_, *current, slot)) {
        return false;
    }
    inventory_->selected_slot = std::clamp(slot, int32_t{0}, last_slot);
    return true;
}

std::optional<float> MushroomStewInputs::health(bool maximum) const {
    if (!env_ || !client_type_ || !player_ || env_->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame refs(env_, 4);
    if (!refs) {
        return std::nullopt;
    }
    const bool modern = version_ == GameVersion::modern;
    const JniClassLookup lookup(env_, client_type_);
    const auto living = lookup.find(modern ? "bvi" : "pr");
    if (!living || !env_->IsInstanceOf(player_, living)) {
        return std::nullopt;
    }
    const auto name = maximum ? (modern ? "eS" : "bu") : (modern ? "eD" : "bn");
    const auto method = get_method(env_, living, name, "()F");
    if (!method) {
        return std::nullopt;
    }
    const auto value = env_->CallFloatMethod(player_, method);
    return clear_jni_error(env_) ? std::nullopt : std::optional{value};
}

std::optional<float> MushroomStewInputs::current_health() const {
    return health(false);
}

std::optional<float> MushroomStewInputs::maximum_health() const {
    return health(true);
}

int32_t MushroomStewInputs::stew_slot() {
    const auto current = inventory();
    if (!current || env_->ExceptionCheck()) {
        return no_slot;
    }
    const LocalFrame refs(env_, 8);
    if (!refs) {
        return no_slot;
    }
    const bool modern = version_ == GameVersion::modern;
    const JniClassLookup lookup(env_, client_type_);
    const auto item_type = lookup.find(modern ? "cwm" : "zw");
    const auto id = item_type ? checked_jni(env_, host_get_static_method_id(env_, 
        item_type, modern ? "a" : "b", modern ? "(Lcwm;)I" : "(Lzw;)I")) : nullptr;
    if (!id) {
        return no_slot;
    }
    const auto expected = modern ? modern_stew_id : legacy_stew_id;
    return find_hotbar_item(env_, lookup, modern, current->inventory, [&](jobject item) {
        const auto value = env_->CallStaticIntMethod(item_type, id, item);
        return !clear_jni_error(env_) && value == expected;
    });
}

int32_t MushroomStewInputs::restore_weapon_slot(bool allow_axe) {
    const auto current = inventory();
    if (!current || env_->ExceptionCheck()) {
        return no_slot;
    }
    const LocalFrame refs(env_, 10);
    if (!refs) {
        return no_slot;
    }
    const bool modern = version_ == GameVersion::modern;
    const JniClassLookup lookup(env_, client_type_);
    const auto sword = lookup.find(modern ? "cye" : "aay");
    const auto trident = modern ? lookup.find("cyj") : nullptr;
    const auto mace = modern ? lookup.find("cxc") : nullptr;
    const auto axe = allow_axe ? lookup.find(modern ? "cus" : "yl") : nullptr;
    return find_hotbar_item(env_, lookup, modern, current->inventory, [&](jobject item) {
        return (sword && env_->IsInstanceOf(item, sword)) ||
               (trident && env_->IsInstanceOf(item, trident)) ||
               (mace && env_->IsInstanceOf(item, mace)) ||
               (axe && env_->IsInstanceOf(item, axe));
    });
}

}
