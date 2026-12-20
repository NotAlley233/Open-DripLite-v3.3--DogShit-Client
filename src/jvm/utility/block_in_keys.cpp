#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "block_in_keys.hpp"

#include "../world_entities.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>

namespace opendrip {
namespace {

using world_entities::get_field;

struct KeyMapping {
    int code;
    int vk;
};

template <std::size_t Count>
int mapped_key(const KeyMapping (&mapping)[Count], int code) {
    const auto* match = std::lower_bound(std::begin(mapping), std::end(mapping), code,
                                         [](KeyMapping entry, int value) { return entry.code < value; });
    if (match != std::end(mapping) && match->code == code) {
        return match->vk;
    }
    return static_cast<int>(MapVirtualKeyW(static_cast<UINT>(code), MAPVK_VSC_TO_VK_EX));
}

// Shared input conversion at 0xe5d50, used by physical reconciliation.
int scan_code_to_physical_key(int code) {
    constexpr std::uint8_t consecutive_scan_codes[] = {
        27, 49, 50, 51, 52, 53, 54, 55, 56, 57, 48, 189, 187, 8, 9, 81, 87, 69, 82, 84, 89,
        85, 73, 79, 80, 219, 221, 13, 162, 65, 83, 68, 70, 71, 72, 74, 75, 76, 186, 222, 223,
        160, 220, 90, 88, 67, 86, 66, 78, 77, 188, 190, 191, 161, 106, 164, 32, 20, 112, 113,
        114, 115, 116, 117, 118, 119, 120, 121, 144, 145, 103, 104, 105, 109, 100, 101, 102, 107,
        97, 98, 99, 96, 110,
    };
    constexpr KeyMapping other_scan_codes[] = {
        {87, VK_F11}, {88, VK_F12}, {100, VK_F13}, {101, VK_F14}, {102, VK_F15}, {112, VK_KANA},
        {121, VK_CONVERT}, {123, VK_NONCONVERT}, {148, VK_KANJI}, {157, VK_RCONTROL}, {179, VK_SEPARATOR},
        {181, VK_DIVIDE}, {183, VK_SNAPSHOT}, {184, VK_RMENU}, {192, VK_OEM_8}, {197, VK_PAUSE},
        {199, VK_HOME}, {200, VK_UP}, {201, VK_PRIOR}, {203, VK_LEFT}, {205, VK_RIGHT}, {207, VK_END},
        {208, VK_DOWN}, {209, VK_NEXT}, {210, VK_INSERT}, {211, VK_DELETE}, {219, VK_LWIN}, {220, VK_RWIN},
        {221, VK_APPS}, {223, VK_SLEEP},
    };
    if (code > 0 && static_cast<std::size_t>(code) <= std::size(consecutive_scan_codes)) {
        return consecutive_scan_codes[code - 1];
    }
    return mapped_key(other_scan_codes, code);
}

// Shared input conversion at 0xe6260, used by the movement-message filter.
int filter_virtual_key(int code) {
    if (code == VK_SPACE || (code >= '0' && code <= '9') || (code >= 'A' && code <= 'Z')) {
        return code;
    }
    if (code >= 290 && code <= 304) {
        return VK_F1 + code - 290;
    }
    if (code >= 320 && code <= 329) {
        return VK_NUMPAD0 + code - 320;
    }
    constexpr KeyMapping named_keys[] = {
        {39, VK_OEM_7}, {44, VK_OEM_COMMA}, {45, VK_OEM_MINUS}, {46, VK_OEM_PERIOD}, {47, VK_OEM_2},
        {59, VK_OEM_1}, {61, VK_OEM_PLUS}, {91, VK_OEM_4}, {92, VK_OEM_5}, {93, VK_OEM_6}, {96, VK_OEM_3},
        {256, VK_ESCAPE}, {257, VK_RETURN}, {258, VK_TAB}, {259, VK_BACK}, {260, VK_INSERT}, {261, VK_DELETE},
        {262, VK_RIGHT}, {263, VK_LEFT}, {264, VK_DOWN}, {265, VK_UP}, {266, VK_PRIOR}, {268, VK_HOME},
        {269, VK_END}, {280, VK_CAPITAL}, {281, VK_SCROLL}, {282, VK_NUMLOCK}, {283, VK_SNAPSHOT}, {284, VK_PAUSE},
        {330, VK_DECIMAL}, {331, VK_DIVIDE}, {332, VK_MULTIPLY}, {333, VK_SUBTRACT}, {334, VK_ADD},
        {335, VK_SEPARATOR}, {340, VK_LSHIFT}, {341, VK_LCONTROL}, {342, VK_LMENU}, {344, VK_RSHIFT},
        {345, VK_RCONTROL}, {346, VK_RMENU},
    };
    return mapped_key(named_keys, code);
}

int fallback_glfw_scancode(int code) {
    const auto scan = MapVirtualKeyW(static_cast<UINT>(filter_virtual_key(code)), MAPVK_VK_TO_VSC_EX);
    if ((scan >> 8) == 0xe0) {
        return static_cast<int>(0x100 | (scan & 0xff));
    }
    return static_cast<int>(scan);
}

int convert_key_code(int code, HotbarKeyConversion conversion) {
    if (code == 0) {
        return 0;
    }
    return conversion == HotbarKeyConversion::input_filter ? filter_virtual_key(code) : scan_code_to_physical_key(code);
}

}

bool Module39Keys::bind(JNIEnv* env, GameVersion version, jclass client_type, jobject settings, bool bind_scan_codes) {
    *this = {};
    if (!env || !client_type || !settings) {
        return false;
    }
    env_ = env;
    modern_ = version == GameVersion::modern;
    const JniClassLookup lookup(env, client_type);
    const auto settings_type = checked_jni(env, env->GetObjectClass(settings));
    const auto binding_type = lookup.find(modern_ ? "fli" : "avb");
    if (!settings_type || !binding_type) {
        return false;
    }
    const auto array = get_field(env, settings_type, modern_ ? "V" : "ax", modern_ ? "[Lfli;" : "[Lavb;");
    down_ = get_field(env, binding_type, modern_ ? "p" : "h", "Z");
    presses_ = get_field(env, binding_type, modern_ ? "q" : "i", "I");
    if (!array) {
        return false;
    }
    if (bind_scan_codes && modern_) {
        const auto input_key = lookup.find("feq$a");
        key_ = get_field(env, binding_type, "o", "Lfeq$a;");
        code_ = input_key ? get_field(env, input_key, "c", "I") : nullptr;
        const auto glfw = GetModuleHandleW(L"glfw.dll");
        if (glfw) {
            const auto symbol = GetProcAddress(glfw, "glfwGetKeyScancode");
            static_assert(sizeof(symbol) == sizeof(get_glfw_scancode_));
            std::memcpy(&get_glfw_scancode_, &symbol, sizeof(symbol));
        }
    } else if (bind_scan_codes) {
        code_ = get_field(env, binding_type, "g", "I");
    }
    if (bind_scan_codes && (!code_ || (modern_ && !key_))) {
        return false;
    }
    const auto bindings = static_cast<jobjectArray>(checked_jni(env, env->GetObjectField(settings, array)));
    if (!bindings) {
        return false;
    }
    const auto count = env->GetArrayLength(bindings);
    if (clear_jni_error(env) || count <= static_cast<jint>(Module39Binding::jump)) {
        return false;
    }
    bindings_ = bindings;
    binding_count_ = count;
    return true;
}

jobject Module39Keys::binding_at(Module39Binding binding) const {
    const auto index = static_cast<jint>(binding);
    if (index >= binding_count_ ||
        (binding != Module39Binding::drop && binding != Module39Binding::inventory &&
         (binding < Module39Binding::use || binding > Module39Binding::sprint))) {
        return nullptr;
    }
    return checked_jni(env_, env_->GetObjectArrayElement(bindings_, index));
}

std::optional<bool> Module39Keys::read_down(jobject binding) const {
    if (!binding || !down_) {
        return std::nullopt;
    }
    const auto pressed = env_->GetBooleanField(binding, down_);
    return clear_jni_error(env_) ? std::nullopt : std::optional<bool>{pressed != JNI_FALSE};
}

bool Module39Keys::write_down(jobject binding, bool pressed) const {
    if (!binding || !down_ || (pressed && !presses_)) {
        return false;
    }
    env_->SetBooleanField(binding, down_, pressed ? JNI_TRUE : JNI_FALSE);
    if (clear_jni_error(env_)) {
        return false;
    }
    if (!pressed) {
        return true;
    }
    const auto clicks = env_->GetIntField(binding, presses_);
    if (clear_jni_error(env_)) {
        return false;
    }
    const auto next = clicks == std::numeric_limits<jint>::max() ? std::numeric_limits<jint>::min() : clicks + 1;
    env_->SetIntField(binding, presses_, next);
    return !clear_jni_error(env_);
}

bool Module39Keys::binding_down(Module39Binding binding) const {
    if (!bindings_) {
        return false;
    }
    const LocalFrame refs(env_, 1);
    return refs && read_down(binding_at(binding)).value_or(false);
}

bool Module39Keys::set_binding(Module39Binding binding, bool pressed) const {
    if (!bindings_) {
        return false;
    }
    const LocalFrame refs(env_, 1);
    return refs && write_down(binding_at(binding), pressed);
}

std::optional<jint> Module39Keys::key_code(Module39Binding binding) const {
    if (!bindings_ || !code_ || (modern_ && !key_)) {
        return std::nullopt;
    }
    const LocalFrame refs(env_, 2);
    return refs ? read_key_code(binding_at(binding)) : std::nullopt;
}

std::optional<jint> Module39Keys::read_key_code(jobject key) const {
    if (modern_ && key) {
        key = checked_jni(env_, env_->GetObjectField(key, key_));
    }
    if (!key) {
        return std::nullopt;
    }
    const auto code = env_->GetIntField(key, code_);
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    if (!modern_) {
        return code;
    }
    if (code <= 0) {
        return 0;
    }
    if (get_glfw_scancode_) {
        return get_glfw_scancode_(code);
    }
    return code < 32 ? 0 : fallback_glfw_scancode(code);
}

int Module39Keys::virtual_key(Module39Binding binding) const {
    return converted_key(binding, HotbarKeyConversion::input_filter);
}

int32_t Module39Keys::scan_code(Module39Binding binding) const {
    return key_code(binding).value_or(0);
}

int Module39Keys::physical_virtual_key(Module39Binding binding) const {
    return converted_key(binding, HotbarKeyConversion::scan_code);
}

int Module39Keys::converted_key(Module39Binding binding, HotbarKeyConversion conversion) const {
    return convert_key_code(scan_code(binding), conversion);
}

std::array<int32_t, 9> Module39Keys::hotbar_virtual_keys(HotbarKeyConversion conversion) const {
    std::array<int32_t, 9> keys{};
    const auto count = static_cast<jsize>(keys.size());
    if (!bindings_ || !code_ || (modern_ && !key_) || env_->ExceptionCheck()) {
        return keys;
    }

    const auto first = binding_count_ - count;
    for (jsize slot = std::max<jsize>(0, -first); slot < count; ++slot) {
        const LocalFrame refs(env_, 2);
        if (!refs) {
            break;
        }
        const auto binding = checked_jni(env_, env_->GetObjectArrayElement(bindings_, first + slot));
        keys[static_cast<std::size_t>(slot)] = convert_key_code(read_key_code(binding).value_or(0), conversion);
    }
    return keys;
}

std::optional<WindowBindingMessages> Module39Keys::window_messages(GameVersion version, int virtual_key) noexcept {
    if (virtual_key <= 0) {
        return std::nullopt;
    }
    const bool modern = version == GameVersion::modern;
    const auto key = static_cast<uint32_t>(virtual_key);
    const auto wparam = modern ? 0u : key;
    const auto payload = modern ? (MapVirtualKeyA(key, MAPVK_VK_TO_VSC_EX) << 16) | 1u : 0x001f0001u;
    return WindowBindingMessages{virtual_key, {WM_KEYDOWN, wparam, payload},
                                 {WM_KEYUP, wparam, payload | 0xc0000000u}, (payload & 0x80000000u) != 0};
}

bool Module39Keys::reconcile(Module39Binding binding) const {
    const auto code = key_code(binding);
    if (!code || !*code) {
        return code.has_value();
    }
    const LocalFrame refs(env_, 1);
    const auto key = refs ? binding_at(binding) : nullptr;
    const auto down = read_down(key);
    const bool physical_down = GetAsyncKeyState(scan_code_to_physical_key(*code)) < 0;
    return down && (*down == physical_down || write_down(key, physical_down));
}

}
