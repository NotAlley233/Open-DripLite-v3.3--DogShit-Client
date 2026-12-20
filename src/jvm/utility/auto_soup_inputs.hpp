#pragma once

#include "auto_item_inputs.hpp"

namespace opendrip {

// The adapter and returned inventory references belong to the caller's JNI local frame.
class MushroomStewInputs {
public:
    MushroomStewInputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player);

    bool inventory_available();
    int32_t selected_slot();
    std::optional<float> current_health() const;
    std::optional<float> maximum_health() const;
    int32_t stew_slot();
    int32_t restore_weapon_slot(bool allow_axe = false);
    std::optional<BlockingAxeInput> inventory();
    bool select_slot(int32_t slot);

private:
    std::optional<float> health(bool maximum) const;

    JNIEnv* env_;
    GameVersion version_;
    jclass client_type_;
    jobject player_;
    bool inventory_read_ = false;
    std::optional<BlockingAxeInput> inventory_;
};

}
