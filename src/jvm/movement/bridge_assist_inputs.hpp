#pragma once

#include "../../modules/movement/bridge_assist.hpp"

#include <jni.h>

namespace opendrip {

enum class GameVersion;

// References belong to the caller's JNI local frame.
class Module13Inputs {
public:
    Module13Inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player, jobject world);

    bool read_pitch(Module13Frame& frame);
    bool read_on_ground(Module13Frame& frame);
    Module13MainHand main_hand();
    bool offhand_block();
    bool geometry(bool needs_movement_speed, Module13Geometry& geometry);
    std::optional<bool> block_is_air(int32_t x, int32_t y, int32_t z);

private:
    bool bind_world();

    JNIEnv* env_;
    GameVersion version_;
    jclass client_type_;
    jobject player_, world_;
    bool modern_;

    std::optional<bool> world_bound_;
    jclass cell_type_ = nullptr, block_type_ = nullptr;
    jmethodID cell_constructor_ = nullptr, world_state_ = nullptr;
    jmethodID state_block_ = nullptr, block_key_ = nullptr;
};

}
