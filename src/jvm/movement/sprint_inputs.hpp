#pragma once

#include "../../modules/movement/sprint.hpp"

#include <jni.h>
#include <optional>

namespace opendrip {

enum class GameVersion;

// Use the host within the lifetime of this adapter and the caller's JNI local frame.
class Module35Inputs {
public:
    Module35Inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player, jobject settings,
                   std::optional<bool>* frame_sprinting = nullptr);
    Module35Host host() noexcept;

private:
    void set_binding(bool pressed) const;
    void bind_entity();
    bool sprinting();
    void set_sprinting(bool enabled);

    JNIEnv* env_;
    GameVersion version_;
    jclass client_type_;
    jobject player_, settings_;
    std::optional<bool>* frame_sprinting_;
    bool entity_checked_ = false;
    jmethodID sprinting_ = nullptr, set_sprinting_ = nullptr;
};

}
