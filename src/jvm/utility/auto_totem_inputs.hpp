#pragma once

#include "../../modules/utility/auto_totem.hpp"

#include <jni.h>

namespace opendrip {

// This adapter uses 1.21.4 references from the caller's active JNI local frame.
class OffhandTotemInputs {
public:
    OffhandTotemInputs(JNIEnv* env, jclass client_type, jobject client, jobject player, jobject screen);

    bool inventory_screen() const;
    std::optional<float> current_health() const;
    std::optional<float> maximum_health() const;
    bool fire_resistance() const;
    bool regeneration() const;
    OffhandTotemStack offhand();
    bool offhand_empty() const;
    bool inventory_has_totem() const;
    int32_t menu_totem_slot() const;
    bool swap_with_offhand(int32_t slot) const;

private:
    bool ready() const;
    bool has_effect(const char* holder_field) const;

    JNIEnv* env_;
    jclass client_type_;
    jobject client_;
    jobject player_;
    jobject screen_;
    jobject offhand_stack_ = nullptr;
};

} // namespace opendrip
