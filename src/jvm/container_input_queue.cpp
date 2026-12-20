#include "container_input_queue.hpp"

#include "utility/auto_item_bucket_inputs.hpp"
#include "jni_objects.hpp"
#include "minecraft.hpp"
#include "utility/block_in_keys.hpp"
#include "../win_filetime.hpp"

#include <exception>
#include <limits>

namespace opendrip {
namespace {

INPUT key_packet(uint16_t key, bool scan, bool pressed) noexcept {
    INPUT packet{};
    packet.type = INPUT_KEYBOARD;
    packet.ki.wVk = scan ? 0 : key;
    packet.ki.wScan = scan ? key : 0;
    packet.ki.dwFlags = (scan ? KEYEVENTF_SCANCODE : 0) | (pressed ? 0 : KEYEVENTF_KEYUP);
    return packet;
}

bool input_is_pressed(const INPUT& packet) noexcept {
    return (packet.ki.dwFlags & KEYEVENTF_KEYUP) == 0;
}

}

void ContainerInputQueue::enqueue(ContainerKeyRoute route, int32_t key, bool pressed, uint64_t deadline) noexcept {
    if (route == ContainerKeyRoute::logical || route == ContainerKeyRoute::logical_scan) {
        bindings_.enqueue({deadline, key, pressed, route == ContainerKeyRoute::logical_scan});
    } else {
        try {
            window_actions_.push_back({route, key, pressed, deadline});
        } catch (const std::exception&) {
        }
    }
}

void ContainerInputQueue::send_shift(HWND window, bool modern, bool pressed) noexcept {
    if (pressed && (!window || GetForegroundWindow() != window)) {
        return;
    }
    if (pressed == shift_down_) {
        return;
    }
    INPUT packet = pressed ? key_packet(modern ? 0x2a : VK_LSHIFT, modern, true) : shift_press_;
    if (!pressed) {
        packet.ki.dwFlags |= KEYEVENTF_KEYUP;
    }
    if (SendInput(1, &packet, sizeof(packet)) == 1) {
        shift_down_ = pressed;
        shift_press_ = packet;
    }
}

bool ContainerInputQueue::needs_dispatch() const noexcept {
    return !bindings_.empty() || !window_actions_.empty() || shift_down_ || inventory_scan_down_;
}

void ContainerInputQueue::cancel() noexcept {
    bindings_.clear();
    window_actions_.clear();
    send_shift(nullptr, false, false);
    if (inventory_scan_down_) {
        auto packet = key_packet(inventory_scan_down_, true, false);
        if (SendInput(1, &packet, sizeof(packet)) == 1) {
            inventory_scan_down_ = 0;
        }
    }
}

void ContainerInputQueue::dispatch(GameVersion version, ScheduledWindowRoute& route, Module39Keys& keys,
                                  bool ready, bool interactable, void* context, void (*select_hotbar)(void*, int32_t)) {
    if (!ready) {
        cancel();
        return;
    }
    if (window_actions_.empty() && bindings_.empty()) {
        return;
    }

    enum class KeyOwner { shift, inventory, other };
    struct Dispatch {
        Module39Keys& keys;
        std::vector<INPUT> packets;
        std::vector<KeyOwner> owners;
        uint16_t inventory_scan;

        void append(INPUT input, KeyOwner owner) {
            packets.push_back(input);
            owners.push_back(owner);
        }
    } output{keys, {}, {}, inventory_scan_down_};

    std::vector<WindowAction> due;
    due.reserve(window_actions_.size());
    auto retained = window_actions_.begin();
    for (const auto& action : window_actions_) {
        if (action.deadline <= windows_unix_millis()) {
            due.push_back(action);
        } else {
            *retained++ = action;
        }
    }
    window_actions_.erase(retained, window_actions_.end());

    const bool modern = version == GameVersion::modern;
    for (auto action : due) {
        if (action.route == ContainerKeyRoute::hotbar) {
            if (interactable) {
                select_hotbar(context, action.key);
            } else if (action.source < 3) {
                action.deadline = windows_unix_millis() + 50;
                ++action.source;
                window_actions_.push_back(action);
            }
        } else if (action.route == ContainerKeyRoute::window_alt) {
            if (action.pressed || shift_down_) {
                output.append(key_packet(static_cast<uint16_t>(action.key), modern, action.pressed), KeyOwner::shift);
            }
        } else if (const auto binding = Module39Keys::window_messages(version, action.key)) {
            route.send_binding(*binding, action.pressed);
        }
    }
    bindings_.dispatch({
        &output, true, false,
        [](void* input, int32_t slot) {
            const auto& self = *static_cast<Dispatch*>(input);
            const auto binding = static_cast<Module39Binding>(slot);
            const auto code = self.keys.scan_code(binding);
            return code == 0 && binding == Module39Binding::inventory ? self.inventory_scan : code;
        },
        nullptr,
        [](void* input, const std::vector<ScheduledScanInput>& scans) {
            auto& self = *static_cast<Dispatch*>(input);
            for (const auto& scan : scans) {
                auto code = scan.code;
                const bool inventory = scan.slot == static_cast<int32_t>(Module39Binding::inventory);
                if (inventory) {
                    if (!scan.pressed && self.inventory_scan) {
                        code = self.inventory_scan;
                    }
                    self.inventory_scan = scan.pressed ? code : 0;
                }
                self.append(key_packet(code, true, scan.pressed), inventory ? KeyOwner::inventory : KeyOwner::other);
            }
        },
    }, [](void*) { return windows_unix_millis(); });

    if (output.packets.empty() || output.packets.size() > (std::numeric_limits<UINT>::max)()) {
        return;
    }
    const auto accepted = SendInput(static_cast<UINT>(output.packets.size()), output.packets.data(), sizeof(INPUT));
    for (UINT index = 0; index < accepted; ++index) {
        const auto& packet = output.packets[index];
        if (output.owners[index] == KeyOwner::shift) {
            shift_down_ = input_is_pressed(packet);
            shift_press_ = packet;
        } else if (output.owners[index] == KeyOwner::inventory) {
            inventory_scan_down_ = input_is_pressed(packet) ? packet.ki.wScan : 0;
        }
    }
    for (std::size_t index = accepted; index < output.packets.size(); ++index) {
        if (input_is_pressed(output.packets[index])) {
            continue;
        }
        if (output.owners[index] == KeyOwner::shift && shift_down_) {
            send_shift(nullptr, modern, false);
            if (shift_down_) {
                enqueue(ContainerKeyRoute::window_alt, modern ? 0x2a : VK_LSHIFT, false, windows_unix_millis());
            }
        } else if (output.owners[index] == KeyOwner::inventory && inventory_scan_down_) {
            const auto slot = static_cast<int32_t>(Module39Binding::inventory);
            if (!bindings_.enqueue({windows_unix_millis(), slot, false, true})) {
                cancel();
            }
        }
    }
}

bool Minecraft::dispatch_container_input(JNIEnv* env, GameVersion version, bool input_allowed,
                                        ScheduledWindowRoute& route, ContainerInputQueue& input) {
    const LocalFrame refs(env, 24);
    const auto host = refs && input_allowed && route.available() ? hud_sample_host(env) : std::nullopt;
    const auto settings = host ? hud_sample_settings(env, *host) : nullptr;
    const auto screen = settings && current_screen_ ? env->GetObjectField(host->client, current_screen_) : nullptr;
    const bool screen_available = settings && current_screen_ && !clear_jni_error(env);
    const bool interactable = screen_available && !screen;
    bool inventory_open = false;
    if (screen_available && screen) {
        const JniClassLookup lookup(env, client_class_);
        const auto inventory = lookup.find(version == GameVersion::modern ? "fwc" : "azc");
        const auto container = lookup.find(version == GameVersion::modern ? "fvb" : "ayl");
        inventory_open = (inventory && env->IsInstanceOf(screen, inventory)) ||
                         (container && env->IsInstanceOf(screen, container));
    }
    Module39Keys keys;
    if (settings && (interactable || inventory_open)) {
        keys.bind(env, version, client_class_, settings);
    }
    struct HotbarHost {
        JNIEnv* env;
        GameVersion version;
        jclass client_type;
        jobject player;
    } hotbar{env, version, client_class_, host ? host->player : nullptr};
    input.dispatch(version, route, keys, interactable || inventory_open, interactable, &hotbar,
                   [](void* context, int32_t slot) {
                       const auto& host = *static_cast<HotbarHost*>(context);
                       const LocalFrame refs(host.env, 16);
                       const auto inventory = refs ? read_blocking_axe_bucket_inventory(host.env, host.version,
                           host.client_type, host.player) : std::nullopt;
                       if (inventory) {
                           write_blocking_axe_slot(host.env, *inventory, slot);
                       }
                   });
    return interactable || inventory_open;
}

}
