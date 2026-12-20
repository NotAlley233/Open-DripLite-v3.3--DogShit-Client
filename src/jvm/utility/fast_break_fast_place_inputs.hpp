#pragma once

#include "../../modules/utility/fast_break_fast_place.hpp"

#include <jni.h>

namespace opendrip {

enum class GameVersion;
class JniClassLookup;
namespace world_entities { class EntitySample; }

// The callbacks borrow this adapter and the caller's JNI references for one stage.
class InteractionDelayInputs {
public:
    InteractionDelayInputs(JNIEnv* env, GameVersion version, jclass client_type,
                           jobject client, jobject player, jobject world,
                           world_entities::EntitySample* player_sample = nullptr);

    InteractionDelayHost host() const;
    std::int32_t read_item_use_ticks() const;

private:
    struct ControllerField {
        jobject controller = nullptr;
        jfieldID field = nullptr;
    };

    bool available() const;
    ControllerField controller_field(const char* name, const char* descriptor) const;
    jobject held_item(const JniClassLookup& lookup, bool offhand) const;
    std::optional<std::int32_t> item_id(const JniClassLookup& lookup, jobject item) const;

    std::int32_t read_break_delay() const;
    void write_break_delay(std::int32_t value) const;
    float read_break_progress() const;
    void write_break_progress(float value) const;
    bool holds_break_tool() const;
    bool targets_bed() const;
    FastPlaceItem read_place_item(bool offhand) const;
    std::int32_t read_use_delay() const;
    void write_use_delay(std::int32_t value) const;

    JNIEnv* env_;
    jclass client_type_;
    jobject client_, player_, world_;
    GameVersion version_;
    world_entities::EntitySample* player_sample_;
};

}
