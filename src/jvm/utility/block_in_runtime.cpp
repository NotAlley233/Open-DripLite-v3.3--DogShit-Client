#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "block_in_runtime.hpp"

#include "../visual/fireballs_camera.hpp"
#include "../minecraft.hpp"
#include "block_in_host.hpp"
#include "block_in_keys.hpp"
#include "../../modules/visual/freelook.hpp"

#include <windows.h>

#include <chrono>
#include <limits>

namespace opendrip {

namespace {

uint64_t input_clock_millis() noexcept {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

constexpr auto inventory_binding = static_cast<int32_t>(Module39Binding::inventory);

INPUT scan_packet(uint16_t code, bool pressed) noexcept {
    INPUT packet{};
    packet.type = INPUT_KEYBOARD;
    packet.ki.wScan = code;
    packet.ki.dwFlags = KEYEVENTF_SCANCODE | (pressed ? 0 : KEYEVENTF_KEYUP);
    return packet;
}

}

struct Module39Runtime::Inputs {
    Module39Runtime& runtime;
    Module39Host world;
    Module39InventoryHost inventory;
    Module39Keys keys;
    ViewOverride* view_override;
    HWND window;
    float partial = 0.0f;
    bool modern;
    bool key_bound = false;
    bool use_pressed = false;

    Module39ActionHost actions() noexcept {
        return {
            this,
            [](void* ctx, Module39Angles angles, double distance, float partial) {
                return static_cast<Inputs*>(ctx)->world.aim_ray(angles, distance, partial);
            },
            [](void* ctx, float x, float y) {
                auto& self = *static_cast<Inputs*>(ctx);
                if (self.world.turn(x, y) && self.view_override) {
                    self.view_override->add_physical_turn(x, y);
                }
            },
            [](void* ctx, Module39Binding binding) {
                const auto& self = *static_cast<Inputs*>(ctx);
                return self.key_bound && self.keys.binding_down(binding);
            },
            [](void* ctx, Module39Binding binding, bool pressed) {
                auto& self = *static_cast<Inputs*>(ctx);
                if (self.key_bound) {
                    const bool written = self.keys.set_binding(binding, pressed);
                    if (binding == Module39Binding::use && pressed) {
                        self.use_pressed = written;
                    }
                }
            },
            [](void* ctx, Module39Binding binding) {
                const auto& self = *static_cast<Inputs*>(ctx);
                if (self.key_bound) {
                    self.keys.reconcile(binding);
                }
            },
            [](void* ctx, Module39Binding binding, bool suppress) {
                auto& self = *static_cast<Inputs*>(ctx);
                const auto vk = self.key_bound ? self.keys.virtual_key(binding) : 0;
                if (vk > 0) {
                    self.runtime.suppressed_keys_.set(static_cast<unsigned>(vk) % 128, suppress);
                }
            },
            [](void* ctx, uint32_t delay) {
                auto& self = *static_cast<Inputs*>(ctx);
                const auto use = Module39Binding::use;
                if (!self.runtime.input_queue_.enqueue({input_clock_millis() + delay,
                                                        static_cast<int32_t>(use), false}) && self.use_pressed) {
                    self.keys.set_binding(use, false);
                }
            },
        };
    }

    ScheduledBindingHost input_host(bool ready, bool direct) noexcept {
        return {
            this, ready, direct && keys.supports_direct_binding(),
            [](void* ctx, int32_t slot) {
                return static_cast<Inputs*>(ctx)->keys.scan_code(static_cast<Module39Binding>(slot));
            },
            [](void* ctx, int32_t slot, bool pressed) {
                auto& self = *static_cast<Inputs*>(ctx);
                if (self.keys.set_binding(static_cast<Module39Binding>(slot), pressed) && slot == inventory_binding) {
                    self.runtime.inventory_binding_down_ = pressed;
                }
            },
            [](void* ctx, const std::vector<ScheduledScanInput>& requests) {
                auto& self = *static_cast<Inputs*>(ctx);
                const auto target = self.window;
                if (!target || GetForegroundWindow() != target || requests.size() > std::numeric_limits<UINT>::max()) {
                    return;
                }
                const auto window_id = reinterpret_cast<uintptr_t>(target);
                auto& runtime = self.runtime;
                uint16_t inventory_scan = runtime.inventory_scan_window_ == window_id ? runtime.inventory_scan_down_ : 0;
                std::vector<INPUT> packets;
                packets.reserve(requests.size());
                for (const auto& request : requests) {
                    uint16_t code = request.code;
                    if (request.slot == inventory_binding) {
                        if (!request.pressed && inventory_scan) {
                            code = inventory_scan;
                        }
                        inventory_scan = request.pressed ? code : 0;
                    }
                    packets.push_back(scan_packet(code, request.pressed));
                }
                const auto accepted = SendInput(static_cast<UINT>(packets.size()), packets.data(), sizeof(INPUT));
                for (UINT index = 0; index < accepted; ++index) {
                    if (requests[index].slot != inventory_binding) {
                        continue;
                    }
                    if (requests[index].pressed) {
                        runtime.inventory_scan_down_ = packets[index].ki.wScan;
                        runtime.inventory_scan_window_ = window_id;
                    } else if (runtime.inventory_scan_window_ == window_id) {
                        runtime.inventory_scan_down_ = 0;
                        runtime.inventory_scan_window_ = 0;
                    }
                }
            },
        };
    }

    void release_inventory() {
        if (runtime.inventory_binding_down_ && keys.set_binding(Module39Binding::inventory, false)) {
            runtime.inventory_binding_down_ = false;
        }
        if (runtime.inventory_scan_down_ && window &&
            reinterpret_cast<uintptr_t>(window) == runtime.inventory_scan_window_ && GetForegroundWindow() == window) {
            auto packet = scan_packet(runtime.inventory_scan_down_, false);
            if (SendInput(1, &packet, sizeof(INPUT)) == 1) {
                runtime.inventory_scan_down_ = 0;
                runtime.inventory_scan_window_ = 0;
            }
        }
    }

    Module39BlockQueries blocks() noexcept {
        return {
            this,
            [](void* ctx, Module39Cell cell) {
                const auto& self = *static_cast<Inputs*>(ctx);
                const auto block = self.world.block_key(cell);
                return !block || module39_empty_block(self.modern, *block);
            },
            [](void* ctx, Module39Cell cell) {
                const auto& self = *static_cast<Inputs*>(ctx);
                const auto block = self.world.block_key(cell);
                return block && module39_bed_block(self.modern, *block);
            },
        };
    }

    Module39PhaseOneQueries targets() noexcept {
        return {
            this,
            [](void* ctx) { return static_cast<Inputs*>(ctx)->world.crosshair(); },
            [](void* ctx) { return static_cast<Inputs*>(ctx)->world.crosshair_face(); },
            [](void* ctx) { return static_cast<Inputs*>(ctx)->world.crosshair_point(); },
            [](void* ctx, double distance) {
                auto& self = *static_cast<Inputs*>(ctx);
                return self.world.pick_cell(distance, self.partial);
            },
            [](void* ctx) { return static_cast<Inputs*>(ctx)->world.pick_point(); },
            [](void* ctx) {
                const auto& self = *static_cast<Inputs*>(ctx);
                return self.world.eye_position(self.partial);
            },
            [](void* ctx, const Module39Target& target) { return static_cast<Inputs*>(ctx)->world.obstruction(target); },
        };
    }

    Module39InventoryAccess slots() noexcept {
        return {
            this,
            [](void* ctx, bool prepare) { return static_cast<Inputs*>(ctx)->inventory.frame(prepare); },
            [](void* ctx) { return static_cast<Inputs*>(ctx)->inventory.selected_slot(); },
            [](void* ctx, int32_t slot) { return static_cast<Inputs*>(ctx)->inventory.select(slot); },
        };
    }
};

void Module39Runtime::configure(std::optional<Module39Options> options) {
    if (options && !seeded_) {
        const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        const auto rotation_seed = static_cast<uint32_t>(millis % std::numeric_limits<uint32_t>::max());
        module_ = Module39(rotation_seed, std::random_device{}());
        seeded_ = true;
    }
    if (!options || !options->suppress_movement) {
        suppressed_keys_.reset();
    }
    if (options_ && !options) {
        request_reset();
    }
    options_ = options;
}

void Module39Runtime::request_reset() noexcept {
    suppressed_keys_.reset();
    reset_requested_ = true;
    last_tick_.reset();
}

bool Module39Runtime::key(int32_t key, bool was_down, bool pressed) noexcept {
    if (!options_ || reset_requested_) {
        return false;
    }
    if (pressed && key > 0 && suppressed_keys_.test(static_cast<unsigned>(key) % 128)) {
        return true;
    }
    return module_.key(*options_, key, was_down, pressed);
}

void Module39Runtime::sample(JNIEnv* env, GameVersion version, jclass client_type, jobject client, jobject world,
                             jobject player, jobject settings, MouseSensitivityCache& sensitivity,
                             world_entities::WorldEntityFrame& entities,
                             bool allowed, Module39Stage stage,
                             std::optional<int32_t> tick, double elapsed, ViewOverride* view_override, bool stopping,
                             Module39InputContext input, bool run_stage, bool service_bindings) {
    Inputs inputs{*this, {}, {}, {}, view_override, reinterpret_cast<HWND>(input.window),
                  0.0f, version == GameVersion::modern};
    const bool has_frame = client && world && player && settings;
    const bool reset = reset_requested_ || stopping || (run_stage && (!allowed || !has_frame));
    const bool dispatch = run_stage && options_ && (stage == Module39Stage::four ? module_.blocks_axe_switch()
                                                                               : tick && tick != last_tick_);
    const bool service_input = has_pending_input() && (stopping || (service_bindings && stage == Module39Stage::four));
    if (settings && (reset || dispatch || service_input)) {
        inputs.key_bound = inputs.keys.bind(env, version, client_type, settings);
    }
    if (stopping) {
        if (service_input) {
            if (!input_queue_.empty()) {
                inputs.keys.set_binding(Module39Binding::use, false);
            }
            input_queue_.clear();
        }
    }
    if (reset) {
        module_.reset(inputs.actions());
        suppressed_keys_.reset();
        reset_requested_ = false;
        last_tick_.reset();
    } else if (dispatch) {
        sample_stage(inputs, env, version, client_type, client, world, player, settings, sensitivity, entities,
                     stage, tick, elapsed);
    }
    if (service_input && !stopping) {
        const bool ready = input.window && has_frame && (allowed || input.inventory_screen);
        input_queue_.dispatch(inputs.input_host(ready, allowed), [](void*) { return input_clock_millis(); });
    }
    if (service_input && !input_queue_.release_pending(inventory_binding)) {
        inputs.release_inventory();
    }
}

void Module39Runtime::sample_stage(Inputs& inputs, JNIEnv* env, GameVersion version, jclass client_type,
                                    jobject client, jobject world, jobject player, jobject settings,
                                    MouseSensitivityCache& cache,
                                    world_entities::WorldEntityFrame& entities,
                                    Module39Stage stage, std::optional<int32_t> tick, double elapsed) {
    const auto actions = inputs.actions();
    const auto partial = read_render_partial_tick(env, version, client_type, client);
    const bool bound = partial && inputs.key_bound &&
                       inputs.world.bind(env, version, client_type, client, world, player, settings, entities);
    const auto frame = bound ? inputs.world.player_frame(*partial, elapsed) : std::nullopt;
    if (!frame) {
        module_.reset(actions);
        suppressed_keys_.reset();
        return;
    }
    inputs.partial = *partial;
    if (stage == Module39Stage::four) {
        module_.phase_four(*options_, frame->view, actions);
        return;
    }
    last_tick_ = tick;
    const auto sensitivity = inputs.world.sensitivity(cache);
    if (!sensitivity || !inputs.inventory.bind(env, version, client_type, player)) {
        module_.reset(actions);
        suppressed_keys_.reset();
        return;
    }
    module_.sample_sensitivity(*sensitivity);
    module_.phase_one(*options_, frame->view, frame->on_ground, inputs.blocks(), inputs.targets(), inputs.slots(), actions);
}

}
