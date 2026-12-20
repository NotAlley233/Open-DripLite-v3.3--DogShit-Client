#pragma once

#include "../../modules/combat/velocity.hpp"
#include "../../modules/shared/scheduled_window_events.hpp"

#include <jni.h>

#include <optional>

namespace opendrip {

enum class GameVersion;

namespace world_entities {
class WorldEntityFrame;
}

// The host references belong to the caller's JNI local frame.
class Module38Inputs {
public:
    Module38Inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject world,
                   jobject player, jobject settings);

    bool read_frame(const Module38Options& options, Module38Frame& frame,
                    world_entities::WorldEntityFrame* entities = nullptr);
    bool write_horizontal_velocity(double x, double z) const;
    std::optional<WindowBindingMessages> jump_key();

private:
    jobject motion_owner() const;

    JNIEnv* env_;
    GameVersion version_;
    jclass client_type_;
    jobject world_, player_, settings_;
    jfieldID motion_ = nullptr;
    std::array<jfieldID, 3> motion_fields_{};
};

}
