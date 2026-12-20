#pragma once

#include "../../modules/utility/block_in.hpp"
#include "../../modules/shared/scheduled_bindings.hpp"

#include <bitset>
#include <jni.h>

namespace opendrip {

enum class GameVersion;
class MouseSensitivityCache;
class ViewOverride;
namespace world_entities { class WorldEntityFrame; }

struct Module39InputContext {
    uintptr_t window;
    bool inventory_screen;
};

class Module39Runtime {
public:
    void configure(std::optional<Module39Options> options);
    const std::optional<Module39Options>& options() const noexcept { return options_; }
    bool enabled() const noexcept { return options_.has_value(); }
    bool needs_service() const noexcept { return enabled() || reset_requested_ || has_pending_input(); }
    bool has_pending_input() const noexcept {
        return !input_queue_.empty() || inventory_binding_down_ || inventory_scan_down_ != 0;
    }
    ScheduledBindings& scheduled_bindings() noexcept { return input_queue_; }
    bool blocks_axe_switch() const noexcept { return enabled() && module_.blocks_axe_switch(); }
    std::optional<Module39NoticeRequest> take_notice() noexcept { return module_.take_notice(); }
    // Fixture-only: emit the self-filled reason-one completion on the next notice poll.
    void force_reason_one_for_test() noexcept { module_.force_reason_one_for_test(); }
    bool key(int32_t key, bool was_down, bool pressed) noexcept;
    void request_reset() noexcept;

    void sample(JNIEnv* env, GameVersion version, jclass client_type, jobject client, jobject world,
                jobject player, jobject settings, MouseSensitivityCache& sensitivity,
                world_entities::WorldEntityFrame& entities,
                bool allowed, Module39Stage stage, std::optional<int32_t> tick,
                double elapsed, ViewOverride* view_override, bool stopping,
                Module39InputContext input, bool run_stage = true, bool service_bindings = true);

private:
    struct Inputs;
    void sample_stage(Inputs& inputs, JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                      jobject world, jobject player, jobject settings, MouseSensitivityCache& sensitivity,
                      world_entities::WorldEntityFrame& entities, Module39Stage stage,
                      std::optional<int32_t> tick, double elapsed);
    std::optional<Module39Options> options_;
    std::optional<int32_t> last_tick_;
    std::bitset<128> suppressed_keys_;
    Module39 module_;
    ScheduledBindings input_queue_;
    bool inventory_binding_down_ = false;
    uint16_t inventory_scan_down_ = 0;
    uintptr_t inventory_scan_window_ = 0;
    bool reset_requested_ = false;
    bool seeded_ = false;
};

}
