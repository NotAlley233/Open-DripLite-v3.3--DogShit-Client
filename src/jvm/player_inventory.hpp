#pragma once

#include "world_entity_frame.hpp"

#include <string_view>

namespace opendrip { class SplashEffects; }

namespace opendrip::world_entities {

class PlayerInventoryView {
public:
    static std::optional<PlayerInventoryView> read(JNIEnv* env, GameVersion version, jclass client_type,
                                                   EntitySample& player);

    jobject object() const noexcept { return player_.inventory_; }
    // An empty slot is a valid result. A failed JNI read has no value.
    std::optional<PlayerItemStack> selected_stack() const;
    std::optional<PlayerItemStack> main_stack(jint slot) const;
    // Classify a stack already retained by main_stack.
    std::optional<bool> main_stack_matches_splash(jint slot, const SplashEffects& effects,
                                                 std::string_view substring) const;
    std::optional<jint> first_weapon_slot(bool allow_axe) const;
    std::optional<PlayerItemStack> armor_stack(jint slot) const;
    std::optional<jobject> offhand_stack() const;
    // Classify the captured offhand stack without reading it from the player again.
    std::optional<bool> offhand_has_item() const;

private:
    PlayerInventoryView(JNIEnv* env, GameVersion version, jclass client_type, EntitySample& player)
        : env_(env), version_(version), client_type_(client_type), player_(player) {}

    std::optional<PlayerItemStack> classify_equipment(CachedEquipmentStack& cached) const;

    JNIEnv* env_;
    GameVersion version_;
    jclass client_type_;
    EntitySample& player_;
};

}
