#include "host_names.hpp"
#include "player_inventory.hpp"

#include "splash_effects.hpp"
#include "world_entities.hpp"

#include <algorithm>
#include <new>

namespace opendrip::world_entities {
namespace {

// The caller owns the local frame containing the returned item reference.
std::optional<PlayerItemStack> classify_stack(JNIEnv* env, const JniClassLookup& lookup, bool legacy, jobject stack) {
    if (!stack) {
        return PlayerItemStack{};
    }
    const auto stack_type = checked_jni(env, env->GetObjectClass(stack));
    const auto get_item = stack_type
        ? get_method(env, stack_type, legacy ? "b" : "h", legacy ? "()Lzw;" : "()Lcwm;") : nullptr;
    if (!get_item) {
        return std::nullopt;
    }
    const auto item = env->CallObjectMethod(stack, get_item);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!item) {
        return PlayerItemStack{stack};
    }
    const auto item_type = lookup.find(legacy ? "zw" : "cwm");
    const auto get_id = item_type ? checked_jni(env, host_get_static_method_id(env, 
        item_type, legacy ? "b" : "a", legacy ? "(Lzw;)I" : "(Lcwm;)I")) : nullptr;
    if (!get_id) {
        return std::nullopt;
    }
    const auto id = env->CallStaticIntMethod(item_type, get_id, item);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    return PlayerItemStack{stack, id != 0 ? item : nullptr, id};
}

// A missing Java stack is retryable. A non-null stack is kept before inspecting its item.
std::optional<jobject> retain_equipment_stack(JNIEnv* env, jobject stack, jobject& cached) {
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (stack) {
        cached = checked_jni(env, env->NewGlobalRef(stack));
        if (!cached) {
            return std::nullopt;
        }
    }
    return cached;
}

}

std::optional<PlayerInventoryView> PlayerInventoryView::read(JNIEnv* env, GameVersion version, jclass client_type,
                                                             EntitySample& player) {
    if (!env || !client_type || !player.entity || env->ExceptionCheck()) {
        return std::nullopt;
    }
    if (!player.inventory_) {
        const LocalFrame refs(env);
        if (!refs) {
            return std::nullopt;
        }
        const bool legacy = version == GameVersion::legacy;
        const auto type = JniClassLookup(env, client_type).find(legacy ? "wn" : "coy");
        const auto field = type && env->IsInstanceOf(player.entity, type)
            ? get_field(env, type, legacy ? "bi" : "g", legacy ? "Lwm;" : "Lcox;") : nullptr;
        if (!field || !player.object_field(env, field, player.inventory_)) {
            return std::nullopt;
        }
    }
    return PlayerInventoryView(env, version, client_type, player);
}

std::optional<PlayerItemStack> PlayerInventoryView::selected_stack() const {
    if (!object() || player_.selected_empty_) {
        return PlayerItemStack{};
    }
    auto& slot = player_.selected_slot_;
    if (slot == -1) {
        const LocalFrame refs(env_);
        if (!refs) {
            return std::nullopt;
        }
        const bool legacy = version_ == GameVersion::legacy;
        const auto type = JniClassLookup(env_, client_type_).find(legacy ? "wm" : "cox");
        if (!type) {
            return std::nullopt;
        }
        const auto field = get_field(env_, type, legacy ? "c" : "j", "I");
        const auto selected = field ? env_->GetIntField(object(), field) : 0;
        if (clear_jni_error(env_)) {
            return std::nullopt;
        }
        slot = selected;
    }
    const auto stack = slot >= 0 && slot < player_main_inventory_size
        ? main_stack(slot) : std::optional(PlayerItemStack{});
    if (stack && !stack->item) {
        player_.selected_empty_ = true;
    }
    return stack;
}

std::optional<PlayerItemStack> PlayerInventoryView::main_stack(jint slot) const {
    // On both hosts the main array has 36 slots and excludes armor and offhand.
    if (slot < 0 || slot >= player_main_inventory_size) {
        return std::nullopt;
    }
    if (!object()) {
        return PlayerItemStack{};
    }
    auto& slots = player_.main_stacks_;
    if (slots && slots->stacks[slot].stack) {
        return slots->stacks[slot];
    }

    auto* env = env_;
    const LocalFrame refs(env);
    if (!refs) {
        return std::nullopt;
    }
    const bool legacy = version_ == GameVersion::legacy;
    const JniClassLookup lookup(env, client_type_);
    const auto type = lookup.find(legacy ? "wm" : "cox");
    const auto get_slot = type ? get_method(env, type, "a", legacy ? "(I)Lzx;" : "(I)Lcwq;") : nullptr;
    if (!get_slot) {
        return std::nullopt;
    }
    const auto stack = env->CallObjectMethod(object(), get_slot, slot);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    const auto entry = classify_stack(env, lookup, legacy, stack);
    if (!entry) {
        return std::nullopt;
    }
    if (!entry->item) {
        return PlayerItemStack{};
    }
    if (!slots) {
        slots.reset(new (std::nothrow) EntitySample::MainInventory{});
        if (!slots) {
            return std::nullopt;
        }
    }

    const auto saved_stack = checked_jni(env, env->NewGlobalRef(stack));
    if (!saved_stack) {
        return std::nullopt;
    }
    const auto saved_item = checked_jni(env, env->NewGlobalRef(entry->item));
    if (!saved_item) {
        env->DeleteGlobalRef(saved_stack);
        return std::nullopt;
    }
    auto& cached = slots->stacks[slot];
    cached = {saved_stack, saved_item, entry->id};
    return cached;
}

std::optional<bool> PlayerInventoryView::main_stack_matches_splash(jint slot, const SplashEffects& effects,
                                                                  std::string_view substring) const {
    if (!player_.main_stacks_ || slot < 0 || slot >= player_main_inventory_size || substring.empty()) {
        return false;
    }
    auto& inventory = *player_.main_stacks_;
    const auto& stack = inventory.stacks[slot];
    if (!stack.item) {
        return false;
    }
    const auto read = [&]() -> std::optional<bool> {
        const LocalFrame refs(env_, 8);
        return refs ? effects.matches(env_, stack.stack, stack.item, substring) : std::nullopt;
    };
    if (inventory.splash_effect != substring) {
        try {
            inventory.splash_effect = substring;
        } catch (const std::bad_alloc&) {
            return read();
        }
        inventory.splash_matches.fill(std::nullopt);
    }
    auto& match = inventory.splash_matches[slot];
    if (!match.has_value()) {
        match = read();
    }
    return match;
}

std::optional<jint> PlayerInventoryView::first_weapon_slot(bool allow_axe) const {
    if (!object()) {
        return -1;
    }
    auto& cached = player_.first_weapon_slots_[allow_axe];
    if (cached != -2) {
        return cached;
    }
    const LocalFrame refs(env_);
    if (!refs) {
        return std::nullopt;
    }
    const bool legacy = version_ == GameVersion::legacy;
    const JniClassLookup lookup(env_, client_type_);
    const std::array weapons{lookup.find(legacy ? "aay" : "cye"),
                             legacy ? nullptr : lookup.find("cyj"),
                             legacy ? nullptr : lookup.find("cxc"),
                             allow_axe ? lookup.find(legacy ? "yl" : "cus") : nullptr};
    for (jint slot = 0; slot < 9; ++slot) {
        const auto stack = main_stack(slot);
        if (!stack) {
            return std::nullopt;
        }
        if (stack->item && std::any_of(weapons.begin(), weapons.end(), [&](jclass type) {
                return type && env_->IsInstanceOf(stack->item, type);
            })) {
            cached = slot;
            return cached;
        }
    }
    cached = -1;
    return cached;
}

std::optional<PlayerItemStack> PlayerInventoryView::armor_stack(jint slot) const {
    if (slot < 0 || static_cast<std::size_t>(slot) >= player_.armor_stacks_.size()) {
        return std::nullopt;
    }
    if (!object()) {
        return PlayerItemStack{};
    }
    auto& cached = player_.armor_stacks_[slot];
    if (!cached.value.stack) {
        const LocalFrame refs(env_);
        if (!refs) {
            return std::nullopt;
        }
        const bool legacy = version_ == GameVersion::legacy;
        const auto type = JniClassLookup(env_, client_type_).find(legacy ? "wm" : "cox");
        const auto get_stack = type ? get_method(env_, type, legacy ? "e" : "g",
                                                 legacy ? "(I)Lzx;" : "(I)Lcwq;") : nullptr;
        if (!get_stack || !retain_equipment_stack(env_, env_->CallObjectMethod(object(), get_stack, slot),
                                                  cached.value.stack)) {
            return std::nullopt;
        }
    }
    return classify_equipment(cached);
}

std::optional<jobject> PlayerInventoryView::offhand_stack() const {
    auto& cached = player_.offhand_stack_.value.stack;
    if (version_ == GameVersion::legacy || cached) {
        return cached;
    }
    const LocalFrame refs(env_);
    if (!refs) {
        return std::nullopt;
    }
    const auto living = JniClassLookup(env_, client_type_).find("bvi");
    const auto get_stack = living ? get_method(env_, living, "fa", "()Lcwq;") : nullptr;
    if (!get_stack) {
        return std::optional<jobject>{nullptr};
    }
    return retain_equipment_stack(env_, env_->CallObjectMethod(player_.entity, get_stack), cached);
}

std::optional<bool> PlayerInventoryView::offhand_has_item() const {
    const auto entry = classify_equipment(player_.offhand_stack_);
    return entry ? std::optional(entry->item != nullptr) : std::nullopt;
}

std::optional<PlayerItemStack> PlayerInventoryView::classify_equipment(CachedEquipmentStack& cached) const {
    if (!cached.value.stack || cached.item_read) {
        return cached.value;
    }
    const LocalFrame refs(env_);
    if (!refs) {
        return std::nullopt;
    }
    const auto entry = classify_stack(env_, JniClassLookup(env_, client_type_), version_ == GameVersion::legacy,
                                      cached.value.stack);
    if (!entry) {
        return std::nullopt;
    }
    if (entry->item) {
        cached.value.item = checked_jni(env_, env_->NewGlobalRef(entry->item));
        if (!cached.value.item) {
            return std::nullopt;
        }
    }
    cached.value.id = entry->id;
    cached.item_read = true;
    return cached.value;
}

}
