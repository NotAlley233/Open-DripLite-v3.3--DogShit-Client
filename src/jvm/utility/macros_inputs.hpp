#pragma once

#include "auto_item_inputs.hpp"

#include <string_view>

namespace opendrip {

// Keep the adapter within the caller's JNI local frame.
class Module26Inputs {
public:
    Module26Inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player,
                   std::string_view splash_effect_substring = {});

    bool inventory_available();
    std::optional<int32_t> selected_slot();
    bool select_slot(int32_t slot);
    std::optional<float> health() const;
    int32_t find_slot(int32_t action);

private:
    JNIEnv* env_;
    GameVersion version_;
    jclass client_type_;
    jobject player_;
    std::string_view splash_effect_substring_;
    bool inventory_read_ = false;
    std::optional<BlockingAxeInput> inventory_;
};

}
