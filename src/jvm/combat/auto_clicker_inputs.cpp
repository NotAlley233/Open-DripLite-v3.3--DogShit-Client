#include "../minecraft.hpp"

#include "../../modules/combat/auto_clicker.hpp"
#include "../settings/friends_target.hpp"
#include "../nearest_player.hpp"
#include "../utility/client_mining.hpp"
#include "../world_entities.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

constexpr float target_bearing = 45.0f;
constexpr float target_range = 8.0f;

bool physical_down(int virtual_key) {
    return GetAsyncKeyState(virtual_key) < 0;
}

jobject read_object(JNIEnv* env, jobject owner, jfieldID field) {
    return owner && field ? checked_jni(env, env->GetObjectField(owner, field)) : nullptr;
}

std::optional<int32_t> read_int(JNIEnv* env, jobject owner, jfieldID field) {
    if (!owner || !field) {
        return std::nullopt;
    }
    const auto value = env->GetIntField(owner, field);
    return clear_jni_error(env) ? std::nullopt : std::optional<int32_t>(value);
}

float read_vertical_velocity(JNIEnv* env, const JniClassLookup& lookup, bool modern, jclass entity, jobject player) {
    const auto owner = modern ? read_object(env, player, get_field(env, entity, "az", "Lfbb;")) : player;
    const auto type = modern && owner ? lookup.find("fbb") : entity;
    const auto field = owner && type ? get_field(env, type, modern ? "e" : "w", "D") : nullptr;
    const auto velocity = field ? env->GetDoubleField(owner, field) : 0.0;
    return clear_jni_error(env) ? 0.0f : static_cast<float>(velocity);
}

bool is_instance(JNIEnv* env, const JniClassLookup& lookup, jobject instance, const char* name) {
    const auto type = instance ? lookup.find(name) : nullptr;
    return type && env->IsInstanceOf(instance, type) != JNI_FALSE;
}

jobject selected_item(JNIEnv* env, const JniClassLookup& lookup, bool modern, jobject player) {
    const auto player_type = lookup.find(modern ? "coy" : "wn");
    if (!player_type || !env->IsInstanceOf(player, player_type)) {
        return nullptr;
    }
    const auto inventory = read_object(env, player, get_field(env, player_type, modern ? "g" : "bi",
                                                             modern ? "Lcox;" : "Lwm;"));
    const auto inventory_type = inventory ? lookup.find(modern ? "cox" : "wm") : nullptr;
    if (!inventory_type) {
        return nullptr;
    }
    const auto index = read_int(env, inventory, get_field(env, inventory_type, modern ? "j" : "c", "I"));
    if (!index || *index < 0) {
        return nullptr;
    }
    const auto at = get_method(env, inventory_type, "a", modern ? "(I)Lcwq;" : "(I)Lzx;");
    const auto stack = at ? checked_jni(env, env->CallObjectMethod(inventory, at, *index)) : nullptr;
    const auto stack_type = stack ? lookup.find(modern ? "cwq" : "zx") : nullptr;
    const auto get_item = stack_type ? get_method(env, stack_type, modern ? "h" : "b",
                                                  modern ? "()Lcwm;" : "()Lzw;") : nullptr;
    const auto item = get_item ? checked_jni(env, env->CallObjectMethod(stack, get_item)) : nullptr;
    const auto item_type = item ? lookup.find(modern ? "cwm" : "zw") : nullptr;
    const auto get_id = item_type ? checked_jni(env, host_get_static_method_id(env, 
        item_type, modern ? "a" : "b", modern ? "(Lcwm;)I" : "(Lzw;)I")) : nullptr;
    const auto id = get_id ? env->CallStaticIntMethod(item_type, get_id, item) : 0;
    return !clear_jni_error(env) && id != 0 ? item : nullptr;
}

struct CursorPosition {
    int64_t x;
    int64_t y;
};

std::optional<CursorPosition> read_container_cursor(HWND window) {
    RECT outer{}, client{};
    POINT cursor{};
    if (!window || !GetWindowRect(window, &outer) || !GetClientRect(window, &client) || !GetCursorPos(&cursor)) {
        return std::nullopt;
    }
    const int64_t outer_width = static_cast<int64_t>(outer.right) - outer.left;
    const int64_t client_width = static_cast<int64_t>(client.right) - client.left;
    const int64_t client_height = static_cast<int64_t>(client.bottom) - client.top;
    const auto half_border = (outer_width - client_width) / 2;
    return CursorPosition{cursor.x - half_border - outer.left, cursor.y + client_height + half_border - outer.bottom};
}

std::optional<int32_t> scaled_dimension(double value) {
    const auto dimension = std::ceil(value);
    if (!(dimension >= 1.0 && dimension <= (std::numeric_limits<int32_t>::max)())) {
        return std::nullopt;
    }
    return static_cast<int32_t>(dimension);
}

struct ContainerDimensions {
    int32_t physical_width;
    int32_t physical_height;
    int32_t logical_width;
    int32_t logical_height;

    bool contains(CursorPosition cursor, int64_t left, int64_t top) const {
        const auto scale = [](int64_t point, int32_t physical, int32_t logical) {
            const auto product = static_cast<uint32_t>(point) * static_cast<uint32_t>(physical);
            int32_t signed_product;
            std::memcpy(&signed_product, &product, sizeof(signed_product));
            return signed_product / logical;
        };
        const auto x = [&](int64_t point) { return scale(point, physical_width, logical_width); };
        const auto y = [&](int64_t point) { return scale(point, physical_height, logical_height); };
        return x(left) <= cursor.x && cursor.x <= x(left + 16) &&
               y(top - 1) <= cursor.y && cursor.y <= y(top + 15);
    }
};

struct Module7Inputs {
    JNIEnv* env;
    GameVersion version;
    jclass client_type;
    HWND window;
    bool allow_axe;
    const Module7Host& output;
    jobject client = nullptr, world = nullptr, player = nullptr, screen = nullptr;
    jfieldID display_window = nullptr, display_width = nullptr, display_height = nullptr;
    world_entities::WorldEntityFrame* entities = nullptr;
    world_entities::EntitySample* player_sample = nullptr;
    std::optional<bool>* mining_cache = nullptr;
    std::optional<Module7HeldItem> held{};

    bool modern() const { return version == GameVersion::modern; }

    Module7HeldItem held_item() {
        if (held) {
            return *held;
        }
        held = Module7HeldItem::empty;
        const LocalFrame refs(env, 16);
        if (!refs) {
            return *held;
        }
        const JniClassLookup lookup(env, client_type);
        const auto item = selected_item(env, lookup, modern(), player);
        if (!item) {
            return *held;
        }
        if (is_instance(env, lookup, item, modern() ? "cye" : "aay") ||
            (modern() && (is_instance(env, lookup, item, "cyj") || is_instance(env, lookup, item, "cxc")))) {
            held = Module7HeldItem::strict_weapon;
        } else if (allow_axe && is_instance(env, lookup, item, modern() ? "cus" : "yl")) {
            held = Module7HeldItem::weapon;
        } else {
            held = Module7HeldItem::other;
        }
        return *held;
    }

    int32_t remaining_use_ticks() const {
        return world_entities::read_remaining_use_ticks(env, version, client_type, player, player_sample).value_or(0);
    }

    bool mining() const {
        return read_client_mining(env, version, client_type, client, mining_cache);
    }

    bool block_hit() {
        return radar_crosshair_type(env, version, client_type, client) == 1;
    }

    std::optional<Module7Target> nearest_target() const {
        const LocalFrame refs(env, 24);
        const auto nearest = refs ? read_nearest_player(env, version, client_type, world, player, entities,
                                                        target_bearing, target_range) : nullptr;
        if (!nearest) {
            return std::nullopt;
        }
        const JniClassLookup lookup(env, client_type);
        const auto& profile = world_entities::entity_profile(version);
        const auto entity = lookup.find(profile.entity_type);
        const auto living = lookup.find(modern() ? "bvi" : "pr");
        if (!entity || !living) {
            return std::nullopt;
        }
        const auto id = read_int(env, nearest, get_field(env, entity, modern() ? "p" : "c", "I"));
        const auto hurt = read_int(env, nearest, get_field(env, living, modern() ? "aN" : "au", "I"));
        world_entities::Coordinates coordinates;
        std::array<double, 3> local{}, target{};
        if (!id || !hurt || !coordinates.bind_current(env, lookup, entity, profile) ||
            !coordinates.current(env, player, local) || !coordinates.current(env, nearest, target)) {
            return std::nullopt;
        }
        const double dx = target[0] - local[0];
        const double dy = target[1] - local[1];
        const double dz = target[2] - local[2];
        return Module7Target{*id, *hurt, (dx * dx + dy * dy) + dz * dz};
    }

    std::optional<ContainerDimensions> container_dimensions(const JniClassLookup& lookup) const {
        const auto display = modern() ? read_object(env, client, display_window) : client;
        const auto width = read_int(env, display, display_width);
        const auto height = read_int(env, display, display_height);
        if (!width || !height || *width <= 0 || *height <= 0) {
            return std::nullopt;
        }
        if (modern()) {
            const auto type = lookup.find("fey");
            if (!type) {
                return std::nullopt;
            }
            const auto logical_width = read_int(env, display, get_field(env, type, "u", "I"));
            const auto logical_height = read_int(env, display, get_field(env, type, "v", "I"));
            if (logical_width && logical_height && *logical_width > 0 && *logical_height > 0) {
                return ContainerDimensions{*width, *height, *logical_width, *logical_height};
            }
            return std::nullopt;
        }
        const auto type = lookup.find("avr");
        if (!type) {
            return std::nullopt;
        }
        const auto create = get_method(env, type, "<init>", "(Lave;)V");
        const auto resolution = create ? checked_jni(env, env->NewObject(type, create, client)) : nullptr;
        const auto read_width = resolution ? get_method(env, type, "c", "()D") : nullptr;
        const auto read_height = resolution ? get_method(env, type, "d", "()D") : nullptr;
        if (!read_width || !read_height) {
            return std::nullopt;
        }
        const auto logical_width = scaled_dimension(env->CallDoubleMethod(resolution, read_width));
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        const auto logical_height = scaled_dimension(env->CallDoubleMethod(resolution, read_height));
        if (clear_jni_error(env) || !logical_width || !logical_height) {
            return std::nullopt;
        }
        return ContainerDimensions{*width, *height, *logical_width, *logical_height};
    }

    std::optional<int32_t> container_slot() const {
        const auto cursor = read_container_cursor(window);
        const LocalFrame refs(env, 24);
        if (!cursor || !refs) {
            return std::nullopt;
        }
        const JniClassLookup lookup(env, client_type);
        const auto dimensions = container_dimensions(lookup);
        const auto screen_type = lookup.find(modern() ? "fvb" : "ayl");
        const auto menu_type = lookup.find(modern() ? "csd" : "xi");
        const auto slot_type = lookup.find(modern() ? "cua" : "yg");
        if (!dimensions || !screen_type || !menu_type || !slot_type || !screen ||
            !env->IsInstanceOf(screen, screen_type)) {
            return std::nullopt;
        }
        const auto menu = read_object(env, screen, get_field(env, screen_type, modern() ? "z" : "h",
                                                            modern() ? "Lcsd;" : "Lxi;"));
        const auto left = read_int(env, screen, get_field(env, screen_type, modern() ? "C" : "i", "I"));
        const auto top = read_int(env, screen, get_field(env, screen_type, modern() ? "D" : "r", "I"));
        const auto get_items = get_method(env, menu_type, modern() ? "c" : "a",
                                         modern() ? "()Lka;" : "()Ljava/util/List;");
        const auto get_slot = get_method(env, menu_type, modern() ? "b" : "a", modern() ? "(I)Lcua;" : "(I)Lyg;");
        const auto slot_x = get_field(env, slot_type, modern() ? "e" : "f", "I");
        const auto slot_y = get_field(env, slot_type, modern() ? "f" : "g", "I");
        if (!menu || !left || !top || !get_items || !get_slot || !slot_x || !slot_y) {
            return std::nullopt;
        }
        const auto items = checked_jni(env, env->CallObjectMethod(menu, get_items));
        const auto list_wrapper = modern() && items ? lookup.find("ka") : nullptr;
        const auto list = modern() ? (list_wrapper ? read_object(env, items, get_field(
            env, list_wrapper, "a", "Ljava/util/List;")) : nullptr) : items;
        const auto list_type = list ? checked_jni(env, host_find_class(env, "java/util/List")) : nullptr;
        if (!list_type) {
            return std::nullopt;
        }
        const auto size = get_method(env, list_type, "size", "()I");
        const auto get = get_method(env, list_type, "get", "(I)Ljava/lang/Object;");
        const auto count = size && get ? env->CallIntMethod(list, size) : 0;
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        for (jint index = 0; index < count; ++index) {
            const LocalFrame slot_refs(env, 2);
            if (!slot_refs) {
                return std::nullopt;
            }
            const auto stack = env->CallObjectMethod(list, get, index);
            if (clear_jni_error(env)) {
                return std::nullopt;
            }
            if (stack) {
                const auto slot = checked_jni(env, env->CallObjectMethod(menu, get_slot, index));
                const auto x = read_int(env, slot, slot_x);
                const auto y = read_int(env, slot, slot_y);
                if (x && y && dimensions->contains(*cursor, static_cast<int64_t>(*left) + *x,
                                                    static_cast<int64_t>(*top) + *y)) {
                    return index;
                }
            }
        }
        return std::nullopt;
    }

    Module7Host host() {
        return {
            this,
            [](void* value) { return static_cast<Module7Inputs*>(value)->held_item(); },
            [](void* value) { return static_cast<Module7Inputs*>(value)->remaining_use_ticks(); },
            [](void* value) { return static_cast<Module7Inputs*>(value)->mining(); },
            [](void* value) { return static_cast<Module7Inputs*>(value)->block_hit(); },
            [](void* value) { return static_cast<Module7Inputs*>(value)->nearest_target(); },
            [](void* value) { return static_cast<Module7Inputs*>(value)->container_slot(); },
            [](void* value) {
                const auto& output = static_cast<Module7Inputs*>(value)->output;
                return output.right_button_filter ? output.right_button_filter(output.context) : -1;
            },
            [](void* value, Module7Button button, bool down) {
                const auto& output = static_cast<Module7Inputs*>(value)->output;
                if (output.post_button) {
                    output.post_button(output.context, button, down);
                }
            },
        };
    }
};

}

void Minecraft::sample_module7_phase_one(JNIEnv* env, GameVersion version, Module7& state, bool input_allowed) {
    Module7PhaseOneFrame frame{};
    if (!input_allowed || !env || !current_screen_ || env->ExceptionCheck()) {
        state.phase_one(frame);
        return;
    }
    const LocalFrame refs(env, 24);
    const auto host = refs ? hud_sample_host(env) : std::nullopt;
    const auto settings = host ? hud_sample_settings(env, *host) : nullptr;
    const auto screen = settings ? env->GetObjectField(host->client, current_screen_) : nullptr;
    if (!settings || clear_jni_error(env) || screen) {
        state.phase_one(frame);
        return;
    }
    const bool modern = version == GameVersion::modern;
    const JniClassLookup lookup(env, client_class_);
    const auto entity = lookup.find(world_entities::entity_profile(version).entity_type);
    const auto living = lookup.find(modern ? "bvi" : "pr");
    if (!entity || !living || !env->IsInstanceOf(host->player, living)) {
        state.phase_one(frame);
        return;
    }

    frame.interactable = frame.has_local_player = frame.has_world = frame.has_settings = true;
    const auto hurt = get_field(env, living, modern ? "aN" : "au", "I");
    frame.local_hurt_time = read_int(env, host->player, hurt).value_or(0);
    frame.local_age = read_int(env, host->player, get_field(env, entity, modern ? "af" : "W", "I")).value_or(0);
    frame.last_attack_age = read_int(env, host->player, get_field(env, living, modern ? "cc" : "bl", "I")).value_or(0);
    frame.vertical_velocity = read_vertical_velocity(env, lookup, modern, entity, host->player);
    const auto nearest = read_nearest_player(env, version, client_class_, host->world, host->player,
                                             &world_entities_, target_bearing, target_range);
    if (nearest) {
        frame.nearest_hurt_time = read_int(env, nearest, hurt).value_or(0);
    }
    state.phase_one(frame);
}

void Minecraft::sample_module7_phase_five(JNIEnv* env, GameVersion version, const Module7Options& options,
                                          Module7& state, bool input_allowed, bool allow_axe, uintptr_t window,
                                          const Module7Host& output, const Module7Sources& sources) {
    Module7Inputs inputs{env, version, client_class_, reinterpret_cast<HWND>(window), allow_axe, output};
    Module7PhaseFiveFrame frame{};
    frame.left_down = physical_down(VK_LBUTTON);
    frame.right_down = physical_down(VK_RBUTTON);
    if (!env || !current_screen_ || env->ExceptionCheck()) {
        state.phase_five(options, frame, inputs.host(), sources);
        return;
    }
    const LocalFrame refs(env, 12);
    const auto client = refs && world_frame_available() ? world_view_client_ : nullptr;
    const auto screen = client ? env->GetObjectField(client, current_screen_) : nullptr;
    if (client && !clear_jni_error(env)) {
        frame.has_local_player = frame.has_world = frame.has_settings = true;
        frame.interactable = input_allowed && !screen;
        frame.container_open = input_allowed && screen && is_instance(
            env, JniClassLookup(env, client_class_), screen, inputs.modern() ? "fvb" : "ayl");
        if (frame.container_open) {
            frame.shift_down = physical_down(VK_SHIFT);
            frame.container_shift_down = physical_down(VK_LSHIFT) || physical_down(VK_RSHIFT);
        }
        inputs.client = client;
        inputs.world = world_view_world_;
        inputs.player = world_view_player_;
        inputs.player_sample = &world_view_player_sample_;
        inputs.mining_cache = &world_view_mining_;
        inputs.screen = screen;
        inputs.display_window = display_window_;
        inputs.display_width = display_width_;
        inputs.display_height = display_height_;
        if (frame.interactable || frame.container_open) {
            inputs.entities = &world_entities_;
        }
    }
    state.phase_five(options, frame, inputs.host(), sources);
}

}
