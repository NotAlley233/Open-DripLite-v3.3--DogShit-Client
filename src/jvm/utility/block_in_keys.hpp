#pragma once

#include "../../modules/utility/block_in_actions.hpp"
#include "../../modules/shared/scheduled_window_events.hpp"

#include <jni.h>

#include <array>
#include <optional>

namespace opendrip {

enum class GameVersion;
enum class HotbarKeyConversion { input_filter, scan_code };

// The settings and key array references belong to the caller's JNI local frame.
class Module39Keys {
public:
    bool bind(JNIEnv* env, GameVersion version, jclass client_type, jobject settings, bool bind_scan_codes = true);
    bool binding_down(Module39Binding binding) const;
    bool set_binding(Module39Binding binding, bool pressed) const;
    bool supports_direct_binding() const noexcept { return bindings_ && down_ && presses_; }
    int32_t scan_code(Module39Binding binding) const;
    int virtual_key(Module39Binding binding) const;
    int physical_virtual_key(Module39Binding binding) const;
    int converted_key(Module39Binding binding, HotbarKeyConversion conversion) const;
    std::array<int32_t, 9> hotbar_virtual_keys(HotbarKeyConversion conversion) const;
    static std::optional<WindowBindingMessages> window_messages(GameVersion version, int virtual_key) noexcept;
    bool reconcile(Module39Binding binding) const;

private:
    jobject binding_at(Module39Binding binding) const;
    std::optional<bool> read_down(jobject binding) const;
    bool write_down(jobject binding, bool pressed) const;
    std::optional<jint> key_code(Module39Binding binding) const;
    std::optional<jint> read_key_code(jobject binding) const;

    using GetKeyScancode = int (*)(int);

    JNIEnv* env_ = nullptr;
    jobjectArray bindings_ = nullptr;
    jsize binding_count_ = 0;
    jfieldID down_ = nullptr, presses_ = nullptr, key_ = nullptr, code_ = nullptr;
    GetKeyScancode get_glfw_scancode_ = nullptr;
    bool modern_ = false;
};

}
