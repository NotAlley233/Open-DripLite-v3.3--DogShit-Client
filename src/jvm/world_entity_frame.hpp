#pragma once

#include <jni.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace opendrip {

enum class GameVersion;
class JniClassLookup;

namespace world_entities {

class Coordinates;
class EntityVitality;
class PlayerInventoryView;
class Velocities;

enum class EntityGroup { all, players, living, other };
enum class EntityCounter { age, last_attacker_age, hurt_time, remaining_use_ticks, dropped_age };
enum class EntityFlag { invisible, invisible_to_local, teammate, dropped_item, sneaking };

inline constexpr double unread_coordinate = (std::numeric_limits<double>::max)();
inline constexpr float unread_float = (std::numeric_limits<float>::max)();
inline constexpr jint player_main_inventory_size = 36;

struct PlayerItemStack {
    jobject stack = nullptr;
    jobject item = nullptr;
    jint id = 0;
};

struct CachedEquipmentStack {
    PlayerItemStack value;
    bool item_read = false;
};

struct DroppedItemStack {
    jobject stack = nullptr;
    jobject item = nullptr;
    jint id = -1;
    jint amount = -1;
    std::optional<bool> weapon;
    std::optional<bool> bow;
};

class EntitySample {
public:
    explicit EntitySample(jobject object, EntityGroup group = EntityGroup::other) : entity(object), group_(group) {}

    jobject entity;
    bool in_group(EntityGroup group) const noexcept {
        return group == EntityGroup::all || group == group_ ||
               (group == EntityGroup::living && group_ == EntityGroup::players);
    }
    std::optional<jint> id(JNIEnv* env, jfieldID field);
    std::optional<jobject> bounding_box(JNIEnv* env, jfieldID field);
    std::optional<double> box_coordinate(JNIEnv* env, jobject box, jfieldID field, std::size_t axis, bool maximum);
    bool dropped_box_corner(JNIEnv* env, jobject box, const std::array<jfieldID, 3>& fields, bool maximum,
                            std::array<double, 3>& corner);
    std::optional<jobject> vehicle(JNIEnv* env, jfieldID field);
    std::optional<bool> below_name_score(JNIEnv* env, const JniClassLookup& lookup, jclass player, bool legacy);
    std::optional<float> health(JNIEnv* env, const EntityVitality& vitality);
    std::optional<float> maximum_health(JNIEnv* env, jmethodID method);
    std::optional<float> absorption(JNIEnv* env, jmethodID method);
    std::optional<bool> unavailable(JNIEnv* env, const EntityVitality& vitality);
    std::optional<bool> sneaking(JNIEnv* env, jmethodID method);
    bool is_fireball(JNIEnv* env, jclass type);
    std::optional<DroppedItemStack*> dropped_stack(JNIEnv* env, jmethodID method);
    void clear_derived(JNIEnv* env) noexcept;
    void clear_references(JNIEnv* env) noexcept;
    void clear_angles() noexcept;

    std::optional<float> eye_height(JNIEnv* env, jmethodID method);
    template <typename Reader>
    std::optional<float> body_height(Reader read);
    template <typename Reader>
    std::optional<float> eye_height(Reader read);
    std::optional<float> yaw(JNIEnv* env, jfieldID field);
    std::optional<float> pitch(JNIEnv* env, jfieldID field);
    std::optional<float> body_yaw(JNIEnv* env, GameVersion version, jclass type);
    std::optional<float> body_pitch(JNIEnv* env, GameVersion version, jclass type);
    std::optional<std::array<float, 2>> body_angles(JNIEnv* env, GameVersion version, jclass type, float partial);
    std::optional<float> interpolated_yaw(JNIEnv* env, GameVersion version, const JniClassLookup& lookup,
                                          jclass type, float partial);
    std::optional<float> interpolated_pitch(JNIEnv* env, GameVersion version, jclass type, float partial);

    std::optional<double> current_axis(JNIEnv* env, const Coordinates& coordinates, std::size_t axis);
    std::optional<double> interpolated_axis(JNIEnv* env, const Coordinates& coordinates, float partial, std::size_t axis);

    template <typename Reader>
    std::optional<jint> counter(EntityCounter counter, Reader read);
    template <typename Reader>
    std::optional<bool> flag(EntityFlag flag, Reader read);
    bool profile_name(JNIEnv* env, jmethodID method, const std::string*& name);
    template <typename Reader>
    std::optional<std::uint64_t> classification_key(Reader read);

    template <typename Position>
    bool current(JNIEnv* env, const Coordinates& coordinates, Position& position);

    template <typename Position>
    bool previous(JNIEnv* env, const Coordinates& coordinates, Position& position);

    template <typename Position>
    bool interpolated(JNIEnv* env, const Coordinates& coordinates, float partial, Position& position);

    template <typename Position>
    bool velocity(JNIEnv* env, const Velocities& velocities, Position& velocity);

private:
    friend class WorldEntityFrame;
    friend class PlayerInventoryView;
    using Vector = std::array<double, 3>;
    struct MainInventory {
        std::array<PlayerItemStack, player_main_inventory_size> stacks{};
        std::string splash_effect;
        std::array<std::optional<bool>, player_main_inventory_size> splash_matches{};
    };

    std::optional<float> angle(JNIEnv* env, jfieldID field, float& value);
    std::optional<float> angle_field(JNIEnv* env, jclass type, const char* name, float& value);
    std::optional<jobject> object_field(JNIEnv* env, jfieldID field, jobject& cached);

    EntityGroup group_;
    jint id_ = -1;
    jobject bounding_box_ = nullptr;
    jobject vehicle_ = nullptr;
    jobject scoreboard_ = nullptr;
    std::optional<bool> below_name_score_;
    DroppedItemStack dropped_stack_;
    jobject inventory_ = nullptr;
    jint selected_slot_ = -1;
    bool selected_empty_ = false;
    std::unique_ptr<MainInventory> main_stacks_;
    std::array<jint, 2> first_weapon_slots_{-2, -2};
    std::array<CachedEquipmentStack, 4> armor_stacks_{};
    CachedEquipmentStack offhand_stack_;
    float health_ = unread_float;
    float maximum_health_ = unread_float;
    float absorption_ = unread_float;
    float body_height_ = unread_float;
    float eye_height_ = unread_float;
    float yaw_ = unread_float, pitch_ = unread_float;
    float body_yaw_ = unread_float, previous_body_yaw_ = unread_float;
    float body_pitch_ = unread_float, previous_body_pitch_ = unread_float;
    float interpolated_yaw_ = unread_float, interpolated_pitch_ = unread_float;
    std::optional<bool> unavailable_;
    std::optional<bool> fireball_;
    std::array<jint, 5> counters_{-1, -1, -1, -1, -1};
    std::array<std::optional<bool>, 5> flags_{};
    std::optional<std::string> profile_name_;
    std::uint64_t classification_key_ = 0;
    Vector box_minimum_{unread_coordinate, unread_coordinate, unread_coordinate};
    Vector box_maximum_{unread_coordinate, unread_coordinate, unread_coordinate};
    std::array<bool, 2> dropped_corners_read_{};
    Vector current_{unread_coordinate, unread_coordinate, unread_coordinate};
    Vector previous_{unread_coordinate, unread_coordinate, unread_coordinate};
    Vector interpolated_{unread_coordinate, unread_coordinate, unread_coordinate};
    std::array<float, 3> velocity_{unread_float, unread_float, unread_float};
};

class WorldEntityFrame {
public:
    WorldEntityFrame() = default;
    WorldEntityFrame(const WorldEntityFrame&) = delete;
    WorldEntityFrame& operator=(const WorldEntityFrame&) = delete;
    WorldEntityFrame(WorldEntityFrame&&) noexcept = default;

    // Release JNI references with clear() before overwriting or destroying the frame.
    WorldEntityFrame& operator=(WorldEntityFrame&&) noexcept = default;

    bool capture(JNIEnv* env, GameVersion version, jobject world);
    void clear_derived(JNIEnv* env) noexcept;
    void clear(JNIEnv* env) noexcept;
    bool empty() const noexcept { return entities_.empty(); }

    template <typename Visitor>
    bool visit(JNIEnv* env, Visitor visitor, EntityGroup group = EntityGroup::all);
    EntitySample* find_by_id(JNIEnv* env, jfieldID field, jint id, EntityGroup group);

private:
    std::vector<EntitySample> entities_;
    // Only visit() hands out retained samples, including through find_by_id().
    // Their derived values can be discarded once at the next scope boundary.
    bool visited_ = false;
};

}

}
