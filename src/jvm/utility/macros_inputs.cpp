#include "../host_names.hpp"
#include "macros_inputs.hpp"

#include "../../modules/utility/macros.hpp"
#include "auto_item_bucket_inputs.hpp"
#include "../splash_effects.hpp"
#include "../world_entities.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {
namespace {

using world_entities::get_method;

constexpr int32_t no_slot = -1;
constexpr int32_t last_hotbar_slot = 8;
constexpr int32_t splash_action = 6;

}

Module26Inputs::Module26Inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player,
                               std::string_view splash_effect_substring)
    : env_(env), version_(version), client_type_(client_type), player_(player),
      splash_effect_substring_(splash_effect_substring) {}

bool Module26Inputs::inventory_available() {
    if (!inventory_read_) {
        inventory_ = read_blocking_axe_bucket_inventory(env_, version_, client_type_, player_);
        inventory_read_ = true;
    }
    return inventory_.has_value();
}

std::optional<int32_t> Module26Inputs::selected_slot() {
    return inventory_available() ? std::optional{inventory_->selected_slot} : std::nullopt;
}

bool Module26Inputs::select_slot(int32_t slot) {
    if (!inventory_available() || !write_blocking_axe_slot(env_, *inventory_, slot)) {
        return false;
    }
    inventory_->selected_slot = std::clamp(slot, int32_t{0}, last_hotbar_slot);
    return true;
}

std::optional<float> Module26Inputs::health() const {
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
    const auto method = get_method(env_, living, modern ? "eD" : "bn", "()F");
    if (!method) {
        return std::nullopt;
    }
    const auto value = env_->CallFloatMethod(player_, method);
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    if (std::isnan(value)) {
        return 20.0f;
    }
    return value < 0.0f ? 0.0f : value;
}

int32_t Module26Inputs::find_slot(int32_t action) {
    const bool splash = action == splash_action;
    if (action < 1 || action > splash_action || (splash && splash_effect_substring_.empty()) ||
        !inventory_available() || env_->ExceptionCheck()) {
        return no_slot;
    }
    const LocalFrame refs(env_, 16);
    if (!refs) {
        return no_slot;
    }
    const bool modern = version_ == GameVersion::modern;
    const int32_t revision = host_selection();
    const JniClassLookup lookup(env_, client_type_);
    const auto inventory_class = checked_jni(env_, env_->GetObjectClass(inventory_->inventory));
    const auto stack_class = lookup.find(modern ? "cwq" : "zx");
    const auto item_class = lookup.find(modern ? "cwm" : "zw");
    if (!inventory_class || !stack_class || !item_class) {
        return no_slot;
    }

    const auto read_slot = get_method(env_, inventory_class, "a", modern ? "(I)Lcwq;" : "(I)Lzx;");
    const auto read_item = get_method(env_, stack_class, modern ? "h" : "b", modern ? "()Lcwm;" : "()Lzw;");
    const auto read_id = checked_jni(env_, host_get_static_method_id(env_, 
        item_class, modern ? "a" : "b", modern ? "(Lcwm;)I" : "(Lzw;)I"));
    SplashEffects effects;
    if (!read_slot || !read_item || !read_id || (splash && !effects.bind(env_, lookup, stack_class, !modern))) {
        return no_slot;
    }

    for (jint slot = 0; slot <= last_hotbar_slot; ++slot) {
        const LocalFrame slot_refs(env_, 8);
        if (!slot_refs) {
            return no_slot;
        }
        const auto stack = env_->CallObjectMethod(inventory_->inventory, read_slot, slot);
        if (clear_jni_error(env_)) {
            return no_slot;
        }
        const auto item = stack ? env_->CallObjectMethod(stack, read_item) : nullptr;
        if (clear_jni_error(env_)) {
            return no_slot;
        }
        const auto id = item ? env_->CallStaticIntMethod(item_class, read_id, item) : 0;
        if (clear_jni_error(env_)) {
            return no_slot;
        }
        if (id == 0) {
            continue;
        }
        if (splash) {
            const auto match = effects.matches(env_, stack, item, splash_effect_substring_);
            if (!match) {
                return no_slot;
            }
            if (*match) {
                return slot;
            }
        } else if (module26_matches_item(revision, action, id)) {
            return slot;
        }
    }
    return no_slot;
}

}
