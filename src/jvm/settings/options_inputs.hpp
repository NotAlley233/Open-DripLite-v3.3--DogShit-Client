#pragma once

#include "../../modules/settings/options.hpp"
#include "../utility/fast_break_fast_place_inputs.hpp"

#include <optional>

namespace opendrip {

class Module28Inputs {
public:
    Module28Inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject client, jobject player,
                   world_entities::EntitySample* player_sample = nullptr, std::optional<bool>* mining_cache = nullptr);
    Module28Host host(Module28Buttons buttons);

private:
    std::optional<Module28Food> read_selected_food() const;
    void clear_jump_delay() const;
    void clear_miss_time() const;

    JNIEnv* env_;
    GameVersion version_;
    jclass client_type_;
    jobject client_, player_;
    InteractionDelayInputs delays_;
    std::optional<bool>* mining_cache_;
};

}
