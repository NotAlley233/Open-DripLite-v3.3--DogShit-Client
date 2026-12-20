#pragma once

#include "../../modules/utility/block_in_actions.hpp"
#include "../../modules/utility/block_in_inventory.hpp"
#include "../mouse_controls.hpp"

#include <jni.h>

namespace opendrip {

enum class GameVersion;
namespace world_entities { class WorldEntityFrame; }

struct Module39PlayerFrame {
    Module39ActionFrame view;
    bool on_ground;
};

// The references and method bindings belong to the caller's JNI local frame.
class Module39Host {
public:
    bool bind(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
              jobject world, jobject player, jobject settings, world_entities::WorldEntityFrame& entities);
    std::optional<Module39PlayerFrame> player_frame(float partial, double elapsed) const;
    std::optional<float> sensitivity(MouseSensitivityCache& cache) const;
    std::optional<std::uint64_t> block_key(Module39Cell cell) const;
    Module39Crosshair crosshair();
    std::optional<int32_t> crosshair_face() const;
    std::optional<TrajectoryPosition> crosshair_point() const;
    std::optional<TrajectoryPosition> eye_position(float partial) const;
    std::optional<Module39Cell> pick_cell(double distance, float partial);
    std::optional<TrajectoryPosition> pick_point() const;
    std::optional<Module39Cell> aim_ray(Module39Angles angles, double distance, float partial) const;
    int obstruction(const Module39Target& target) const;
    bool turn(float mouse_x, float mouse_y) const;

private:
    std::optional<int32_t> read_kind(jobject result) const;
    std::optional<int32_t> read_face(jobject result) const;
    std::optional<TrajectoryPosition> read_point(jobject result) const;
    jobject pick_result(double distance, float partial) const;
    bool select_probe_angles(const std::array<float, 6>& angles) const;

    JNIEnv* env_ = nullptr;
    jclass client_type_ = nullptr;
    jobject client_ = nullptr, world_ = nullptr, player_ = nullptr, settings_ = nullptr;
    world_entities::WorldEntityFrame* entities_ = nullptr;
    jobject crosshair_result_ = nullptr, pick_result_ = nullptr;
    bool modern_ = false;
    jclass cell_class_ = nullptr, block_class_ = nullptr, vector_class_ = nullptr, block_hit_class_ = nullptr;
    jfieldID crosshair_ = nullptr, dead_ = nullptr, on_ground_ = nullptr;
    jfieldID hit_kind_field_ = nullptr, hit_face_field_ = nullptr, hit_point_field_ = nullptr;
    jfieldID entity_box_ = nullptr;
    std::array<jfieldID, 6> angle_fields_{};
    std::array<jfieldID, 3> vector_axes_{}, minimum_{}, maximum_{};
    jmethodID health_ = nullptr, eye_height_ = nullptr;
    jmethodID cell_constructor_ = nullptr, world_state_ = nullptr, state_block_ = nullptr, block_key_ = nullptr;
    jmethodID pick_ = nullptr, eye_position_ = nullptr, turn_ = nullptr;
    jmethodID hit_kind_ = nullptr, hit_face_ = nullptr, hit_point_ = nullptr;
    jmethodID ordinal_ = nullptr;
};

class Module39InventoryHost {
public:
    bool bind(JNIEnv* env, GameVersion version, jclass client_type, jobject player);
    std::optional<Module39InventoryFrame> frame(bool prepare) const;
    std::optional<int32_t> selected_slot() const;
    bool select(int32_t slot) const;

private:
    std::optional<jobject> slot(int32_t index) const;
    std::optional<jobject> item(jobject stack) const;
    std::optional<Module39BlockItem> block_kind(jobject item) const;
    std::optional<Module39Item> item_kind(jobject stack) const;

    JNIEnv* env_ = nullptr;
    jobject player_ = nullptr, inventory_ = nullptr, food_component_ = nullptr;
    bool modern_ = false;
    jclass item_class_ = nullptr, item_block_ = nullptr, armor_class_ = nullptr;
    jclass potion_class_ = nullptr, food_class_ = nullptr, splash_class_ = nullptr;
    jfieldID selected_ = nullptr;
    jmethodID slot_ = nullptr, offhand_ = nullptr, stack_item_ = nullptr, item_id_ = nullptr;
    jmethodID item_block_value_ = nullptr, default_state_ = nullptr, solid_ = nullptr;
    jmethodID metadata_ = nullptr, components_ = nullptr, component_value_ = nullptr;
};

}
