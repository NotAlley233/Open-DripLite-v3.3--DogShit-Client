#include "minecraft.hpp"

#include "visual/target_indicator_inputs.hpp"
#include "visual/block_esp_world.hpp"
#include "utility/auto_item_bucket_inputs.hpp"
#include "utility/auto_item_hold_inputs.hpp"
#include "utility/auto_item_inputs.hpp"
#include "utility/auto_item_selection_inputs.hpp"
#include "visual/item_esp_inputs.hpp"
#include "visual/fireballs_camera.hpp"
#include "visual/fireballs_entities.hpp"
#include "utility/anti_bot.hpp"
#include "settings/friends_target.hpp"
#include "utility/refill_inventory.hpp"
#include "utility/fast_break_fast_place_inputs.hpp"
#include "jni_objects.hpp"
#include "movement/bridge_assist_inputs.hpp"
#include "utility/macros_inputs.hpp"
#include "settings/options_inputs.hpp"
#include "movement/sprint_inputs.hpp"
#include "combat/velocity_inputs.hpp"
#include "utility/block_in_runtime.hpp"
#include "utility/block_in_keys.hpp"
#include "utility/auto_soup_inputs.hpp"
#include "utility/auto_totem_inputs.hpp"
#include "visual/chat_panel_cursor.hpp"
#include "visual/name_tags_legacy_font.hpp"
#include "movement/fake_lag_inputs.hpp"
#include "scheduled_window_route.hpp"
#include "combat/triggerbot_inputs.hpp"
#include "combat/triggerbot_timing.hpp"
#include "combat/aim_assist_inputs.hpp"
#include "visual/trajectories_collision.hpp"
#include "visual/trajectories_inputs.hpp"
#include "world_entities.hpp"
#include "combat/reach_history_inputs.hpp"
#include "combat/reach_hit_inputs.hpp"
#include "../modules/utility/anti_bot.hpp"
#include "../modules/utility/macros.hpp"
#include "../modules/visual/trajectories_replay.hpp"

#include <opendrip/client.h>

#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <utility>

namespace opendrip {

namespace {

struct SceneProfile {
    const char* target_class;
    const char* target;
    const char* texture;
    const char* framebuffer;
    const char* helper_class = nullptr;
    const char* enabled = nullptr;
};

struct HudProfile {
    const char* screen;
    const char* screen_signature;
    const char* chat_class_name;
    const char* camera_entity;
    const char* camera_entity_signature;
    const char* gui;
    const char* gui_signature;
    const char* gui_tick;
};

struct DisplayProfile {
    const char* width;
    const char* height;
    const char* window = nullptr;
    const char* window_signature = nullptr;
};

struct RenderFieldProfile {
    const char* name;
    const char* descriptor;
};

struct ClientLayout {
    const char* client_class;
    const char* settings_class;
    const char* player_class;
    const char* world_class;
    const char* singleton;
    const char* settings;
    const char* player;
    const char* world;
    const char* gamma;
    SceneProfile scene;
    HudProfile hud;
    DisplayProfile display;
    RenderFieldProfile renderer;
    RenderFieldProfile manager;
    RenderFieldProfile font;
    const char* option_class = nullptr;
    const char* value = nullptr;
};

// The complete typed layouts used by the two captures. Every lookup,
// including the class signatures used for discovery, starts in these names.
constexpr ClientLayout legacy_layout{
    "Lave;", "Lavh;", "Lbew;", "Lbdb;", "S", "t", "h", "f", "aJ",
    {"Lbfw;", "aF", "g", "f", "Lbqs;", "i"}, {"m", "Laxu;", "awv", "ad", "Lpk;", "q", "Lavo;", "n"},
    {"d", "e"}, {"o", "Lbfk;"}, {"aa", "Lbiu;"}, {"k", "Lavn;"}};
constexpr ClientLayout modern_layout{
    "Lflk;", "Lflo;", "Lgkx;", "Lgga;", "F", "n", "t", "s", "ck",
    {"Lfef;", "aq", "i", "h"}, {"z", "Lfum;", "fti", "u", "Lbum;", "m", "Lfoe;", "am"},
    {"s", "t", "S", "Lfey;"}, {"j", "Lglq;"}, {"V", "Lgsd;"}, {"h", "Lfod;"}, "Lfln;", "k"};

constexpr HostProfile candidates[] = {
    {HostMapping::legacy_notch, 15}, {HostMapping::legacy_notch, 13}, {HostMapping::legacy_notch, 23},
    {HostMapping::legacy_mojang, 15}, {HostMapping::legacy_mojang, 13}, {HostMapping::legacy_mojang, 23},
    {HostMapping::legacy_srg, 15}, {HostMapping::legacy_srg, 13},
    {HostMapping::modern_notch, 54}, {HostMapping::modern_notch, 53}, {HostMapping::modern_notch, 51},
    {HostMapping::modern_notch, 50}, {HostMapping::modern_notch, 49}, {HostMapping::modern_notch, 47},
    {HostMapping::modern_mojang, 54}, {HostMapping::modern_mojang, 40},
    {HostMapping::modern_srg, 54}, {HostMapping::modern_srg, 40},
    {HostMapping::modern_intermediary, 54}, {HostMapping::modern_intermediary, 40},
};

// Several releases share the same singleton and gamma signatures. Restrict
// an explicit selection to the matching naming family and storage layout.
bool accepts_selector(HostProfile candidate, int selector) {
    if (!selector || candidate.selector == selector) return true;
    if (selector < 0 || selector > 255 ||
        !valid_host_profile({candidate.mapping, static_cast<uint8_t>(selector)})) return false;
    if (candidate.mapping == HostMapping::legacy_srg) return candidate.selector == 15 && selector == 23;
    if (host_is_legacy(candidate.mapping) || candidate.mapping == HostMapping::modern_notch) return false;
    return (candidate.selector < 43) == (selector < 43);
}

int requested_selector() {
    const auto* text = std::getenv("OPENDRIP_HOST_SELECTION");
    if (!text || !*text) return 0;
    int result = 0;
    const auto end = text + std::strlen(text);
    const auto parsed = std::from_chars(text, end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end && result > 0 ? result : -1;
}

uint8_t shared_selector(JNIEnv* env, const LoadedClasses& classes, jobject loader, jclass client,
                        HostProfile profile) {
    const auto loaded = [&](const char* signature) { return classes.find(signature, loader, true) != nullptr; };
    if (profile.mapping == HostMapping::legacy_srg) {
        return loaded("Lnet/minecraft/util/NonNullList;") ? 23 : 15;
    }
    const bool intermediary = profile.mapping == HostMapping::modern_intermediary;
    if (profile.selector < 43) {
        return loaded(intermediary ? "Lnet/minecraft/class_2841$class_6561;"
                                   : "Lnet/minecraft/world/level/chunk/PalettedContainer$Data;") ? 40 : 37;
    }
    // Probe the exact candidate spelling. The translation layer hasn't
    // selected a timer namespace yet.
    const auto has_timer = [&](const char* name, const char* signature) {
        const auto id = env->GetFieldID(client, name, signature);
        return !clear_jni_error(env) && id;
    };
    const auto* delta = intermediary ? "Lnet/minecraft/class_9779$class_9781;"
                                     : "Lnet/minecraft/client/DeltaTracker$Timer;";
    if (has_timer(intermediary ? "field_52750" : "deltaTracker", delta)) return 54;
    if (has_timer(intermediary ? "field_1728" : "timer", delta)) return 51;
    const bool old_timer = has_timer(intermediary ? "field_1728" :
                                       profile.mapping == HostMapping::modern_srg ? "f_90991_" : "timer",
                                     intermediary ? "Lnet/minecraft/class_317;" : "Lnet/minecraft/client/Timer;");
    if (!old_timer) return profile.selector;
    if (loaded(intermediary ? "Lnet/minecraft/class_9334;" : "Lnet/minecraft/core/component/DataComponents;")) return 50;
    if (loaded(intermediary ? "Lnet/minecraft/class_8921;" : "Lnet/minecraft/world/TickRateManager;")) return 49;
    if (!intermediary && loaded("Lnet/minecraft/world/level/material/MapColor;")) return 47;
    if (intermediary) {
        // class_3620 already exists before 47. Check the Timer field added
        // to the name table at 47 instead of the unchanged class.
        if (const auto timer = classes.find("Lnet/minecraft/class_317;", loader, true)) {
            const auto tick_delta = env->GetFieldID(timer, "field_1969", "F");
            if (!clear_jni_error(env) && tick_delta) return 47;
        }
    }
    if (loaded(intermediary ? "Lnet/minecraft/class_8080;" : "Lnet/minecraft/world/entity/WalkAnimationState;")) return 45;
    if (intermediary && loaded("Lcom/mojang/math/Matrix4f;")) return 44;
    return 43;
}

jfieldID field(JNIEnv* env, jclass owner, const char* name, const char* descriptor, bool is_static = false) {
    const jfieldID id = is_static ? host_get_static_field_id(env, owner, name, descriptor)
                                  : host_get_field_id(env, owner, name, descriptor);
    return clear_jni_error(env) ? nullptr : id;
}

jfieldID alias_field(JNIEnv* env, jclass owner, std::initializer_list<std::pair<const char*, const char*>> aliases) {
    for (const auto& [name, descriptor] : aliases) {
        if (const auto id = field(env, owner, name, descriptor)) {
            return id;
        }
    }
    return nullptr;
}

}

LoadedClasses::LoadedClasses(JNIEnv* env, jvmtiEnv* ti) : env_(env), ti_(ti) {
    if (ti_->GetLoadedClasses(&count_, &classes_) != JVMTI_ERROR_NONE) return;
    // One snapshot for every candidate. Retain all matches until the
    // caller has applied its loader and initialization constraints.
    for (jint index = 0; index < count_; ++index) {
        char* name = nullptr;
        if (ti_->GetClassSignature(classes_[index], &name, nullptr) != JVMTI_ERROR_NONE) continue;
        try {
            signatures_.emplace(name, classes_[index]);
        } catch (const std::bad_alloc&) {
            signatures_.clear();
            ti_->Deallocate(reinterpret_cast<unsigned char*>(name));
            break;
        }
        ti_->Deallocate(reinterpret_cast<unsigned char*>(name));
    }
}

LoadedClasses::~LoadedClasses() {
    for (jint index = 0; index < count_; ++index) {
        env_->DeleteLocalRef(classes_[index]);
    }
    if (classes_) {
        ti_->Deallocate(reinterpret_cast<unsigned char*>(classes_));
    }
}

jclass LoadedClasses::find(const char* signature, jobject loader, bool match_loader) const {
    if (!signature || !*signature) return nullptr;
    jclass result = nullptr;
    const auto range = signatures_.equal_range(signature);
    for (auto it = range.first; it != range.second; ++it) {
        const auto type = it->second;
        jint status = 0;
        if (ti_->GetClassStatus(type, &status) != JVMTI_ERROR_NONE ||
            !(status & JVMTI_CLASS_STATUS_INITIALIZED)) {
            continue;
        }
        if (match_loader) {
            jobject actual = nullptr;
            if (ti_->GetClassLoader(type, &actual) != JVMTI_ERROR_NONE) {
                continue;
            }
            const bool same = env_->IsSameObject(actual, loader);
            env_->DeleteLocalRef(actual);
            if (!same) {
                continue;
            }
        }
        if (result) {
            return nullptr;
        }
        result = type;
    }
    return result;
}

bool clear_jni_error(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

bool Minecraft::bind(JNIEnv* env, jvmtiEnv* ti, const LoadedClasses& classes, GameVersion version) {
    legacy_ = version == GameVersion::legacy;
    const auto& profile = legacy_ ? legacy_layout : modern_layout;
    const auto requested = requested_selector();
    for (auto candidate : candidates) {
        if (host_is_legacy(candidate.mapping) != legacy_ || !accepts_selector(candidate, requested)) continue;
        if (requested) candidate.selector = static_cast<uint8_t>(requested);
        set_host_profile(candidate);
        const auto client = classes.find(host_descriptor(profile.client_class).c_str());
        if (!client) continue;
        const LocalFrame refs(env, 24);
        jobject loader = nullptr;
        if (!refs || ti->GetClassLoader(client, &loader) != JVMTI_ERROR_NONE) continue;
        const auto find = [&](const char* signature) {
            return classes.find(host_descriptor(signature).c_str(), loader, true);
        };
        const auto settings = find(profile.settings_class);
        const bool boxed_gamma = candidate.selector >= 43;
        const auto option = boxed_gamma ? find(profile.option_class) : nullptr;
        if (!settings || (boxed_gamma && !option)) continue;
        if (!legacy_ && !boxed_gamma) {
            // A rejected boxed layout must not silently rebind as an older
            // direct-double client when its initialized option class is present.
            const auto box = candidate.mapping == HostMapping::modern_intermediary
                ? "Lnet/minecraft/class_7172;" : "Lnet/minecraft/client/OptionInstance;";
            if (classes.find(box, loader, true)) continue;
        }

        const auto instance = field(env, client, profile.singleton, profile.client_class, true);
        if (!instance) continue;
        const auto settings_id = field(env, client, profile.settings, profile.settings_class);
        const auto player = field(env, client, profile.player, profile.player_class);
        const auto world = field(env, client, profile.world, profile.world_class);
        const auto gamma = field(env, settings, profile.gamma, legacy_ ? "F" : profile.option_class);
        if (!settings_id || !player || !world || !gamma) continue;

        const bool shared = (candidate.mapping == HostMapping::legacy_srg && candidate.selector != 13) ||
                            (!legacy_ && candidate.mapping != HostMapping::modern_notch);
        if (shared && !requested) {
            candidate.selector = shared_selector(env, classes, loader, client, candidate);
            set_host_profile(candidate);
        }
        if (option) {
            const auto boxed = checked_jni(env, host_find_class(env, "java/lang/Double"));
            if (!boxed) break;
            option_value_ = field(env, option, profile.value, "Ljava/lang/Object;");
            double_value_ = field(env, boxed, "value", "D");
            if (!option_value_ || !double_value_) continue;
            double_class_ = static_cast<jclass>(env->NewGlobalRef(boxed));
            if (clear_jni_error(env) || !double_class_) break;
        }
        client_class_ = static_cast<jclass>(env->NewGlobalRef(client));
        if (clear_jni_error(env) || !client_class_) {
            release(env);
            return false;
        }
        instance_ = instance;
        settings_ = settings_id;
        player_ = player;
        world_ = world;
        gamma_ = gamma;
        direct_double_gamma_ = !legacy_ && !boxed_gamma;
        if (!option) option_value_ = double_value_ = nullptr;
        shared_host_layout_ = shared && !requested;
        requested_host_layout_ = requested != 0;

        const auto& scene = profile.scene;
        const auto target = find(scene.target_class);
        const auto helper = target && scene.helper_class ? find(scene.helper_class) : nullptr;
        const auto gui_type = find(profile.hud.gui_signature);
        const auto& display = profile.display;
        const auto display_class = display.window_signature ? find(display.window_signature) : client;
        current_screen_ = field(env, client, profile.hud.screen, profile.hud.screen_signature);
        camera_entity_ = field(env, client, profile.hud.camera_entity, profile.hud.camera_entity_signature);
        const auto render_field = [&](const RenderFieldProfile& member) {
            return field(env, client, member.name, member.descriptor);
        };
        player_renderer_.field = render_field(profile.renderer);
        player_render_manager_.field = render_field(profile.manager);
        player_render_font_.field = render_field(profile.font);
        if (version == GameVersion::legacy && current_screen_ && camera_entity_ &&
            view_override_inputs_.bind(env, client, settings)) {
            const LocalFrame locals(env);
            const auto renderer = locals ? JniClassLookup(env, client).find("bfk") : nullptr;
            if (renderer) {
                view_override_world_pass_ = world_entities::get_method(env, renderer, "a", "(IFJ)V");
                view_override_orient_ = world_entities::get_method(env, renderer, "f", "(F)V");
            }
        }
        chat_class_name_ = profile.hud.chat_class_name;
        if (profile.hud.gui) {
            gui_ = field(env, client, profile.hud.gui, profile.hud.gui_signature);
            gui_tick_name_ = profile.hud.gui_tick;
            if (gui_type && gui_) {
                gui_tick_ = field(env, gui_type, gui_tick_name_, "I");
            }
        }
        if (!gui_) {
            gui_ = legacy_
                ? alias_field(env, client, {{"q", "Lavo;"}, {"ingameGUI", "Lnet/minecraft/client/gui/GuiIngame;"},
                                            {"ingameGUI", "Lavo;"}, {"field_71456_v", "Lnet/minecraft/client/gui/GuiIngame;"},
                                            {"field_71456_v", "Lavo;"}})
                : alias_field(env, client, {{"m", "Lfoe;"}, {"gui", "Lnet/minecraft/client/gui/Gui;"},
                                            {"gui", "Lfoe;"}});
        }
        if (display_class) {
            if (display.window_signature) {
                display_window_ = field(env, client, display.window, display.window_signature);
            }
            if (!display.window_signature || display_window_) {
                display_width_ = field(env, display_class, display.width, "I");
                display_height_ = field(env, display_class, display.height, "I");
                if (!legacy_ && (!display_width_ || !display_height_)) {
                    // Both image tables give Window.width/height. Use the
                    // pair together when framebuffer dimensions are absent.
                    display_width_ = field(env, display_class, "q", "I");
                    display_height_ = field(env, display_class, "r", "I");
                }
            }
        }
        if (target) {
            main_render_target_ = field(env, client, scene.target, scene.target_class);
            render_target_ = main_render_target_;
            color_texture_ = field(env, target, scene.texture, "I");
            framebuffer_id_ = field(env, target, scene.framebuffer, "I");
            if (helper && main_render_target_) {
                const auto method = host_get_static_method_id(env, helper, scene.enabled, "()Z");
                if (!clear_jni_error(env) && method) {
                    framebuffer_helper_ = static_cast<jclass>(env->NewGlobalRef(helper));
                    clear_jni_error(env);
                    framebuffer_enabled_ = method;
                }
            }
        }
        return true;
    }
    set_host_mapping(HostMapping::legacy_notch);
    return false;
}

jobject Minecraft::current_render_target(JNIEnv* env, jfieldID target_field) const {
    const auto client = checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
    return client ? checked_jni(env, env->GetObjectField(client, target_field)) : nullptr;
}

bool Minecraft::framebuffer_supported(JNIEnv* env) const {
    if (!framebuffer_helper_) {
        return true;
    }
    const auto enabled = env->CallStaticBooleanMethod(framebuffer_helper_, framebuffer_enabled_);
    return !clear_jni_error(env) && enabled;
}

int32_t Minecraft::scene_texture(JNIEnv* env) const {
    if (!render_target_) {
        return -1;
    }
    if (env->ExceptionCheck()) {
        return 0;
    }
    if (color_texture_ && !framebuffer_supported(env)) {
        return 0;
    }
    const LocalFrame locals(env);
    if (!locals) {
        return 0;
    }
    const auto target = current_render_target(env, render_target_);
    if (!target) {
        return -2;
    }
    const auto texture = color_texture_ ? env->GetIntField(target, color_texture_) : 0;
    return clear_jni_error(env) ? 0 : texture;
}

bool Minecraft::launch_integrated_world(JNIEnv* env, GameVersion, const std::string& folder,
                                        const std::string& name) {
    if (!env || env->ExceptionCheck() || !client_class_ || !instance_ || folder.empty()) {
        return false;
    }
    const LocalFrame locals(env, 24);
    if (!locals) {
        return false;
    }
    const auto client = checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
    if (!client) {
        return false;
    }
    const auto load_class = [&](const char* class_name) -> jclass {
        const auto class_class = checked_jni(env, host_find_class(env, "java/lang/Class"));
        if (!class_class) {
            return nullptr;
        }
        const auto get_loader = host_get_method_id(env, class_class, "getClassLoader", "()Ljava/lang/ClassLoader;");
        const auto loader = get_loader ? checked_jni(env, env->CallObjectMethod(client_class_, get_loader)) : nullptr;
        const auto loader_class = checked_jni(env, host_find_class(env, "java/lang/ClassLoader"));
        const auto load = loader_class
            ? host_get_method_id(env, loader_class, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : nullptr;
        const auto class_name_string = env->NewStringUTF(class_name);
        const auto result = loader && load && class_name_string
            ? static_cast<jclass>(checked_jni(env, env->CallObjectMethod(loader, load, class_name_string)))
            : nullptr;
        env->DeleteLocalRef(class_class);
        if (loader) {
            env->DeleteLocalRef(loader);
        }
        if (loader_class) {
            env->DeleteLocalRef(loader_class);
        }
        if (class_name_string) {
            env->DeleteLocalRef(class_name_string);
        }
        return result;
    };
    const auto settings_class = load_class("adp");
    const auto type_class = load_class("adr");
    if (!settings_class || !type_class) {
        return false;
    }
    const auto game_type_method = host_get_static_method_id(env, settings_class, "a", "(I)Ladp$a;");
    const auto world_type_method = host_get_static_method_id(env, type_class, "a", "(Ljava/lang/String;)Ladr;");
    const auto settings_ctor = host_get_method_id(env, settings_class, "<init>", "(JLadp$a;ZZLadr;)V");
    const auto launch_method = host_get_method_id(env, client_class_, "a",
        "(Ljava/lang/String;Ljava/lang/String;Ladp;)V");
    if (!game_type_method || !world_type_method || !settings_ctor || !launch_method) {
        clear_jni_error(env);
        return false;
    }
    const auto game_type = checked_jni(env, env->CallStaticObjectMethod(settings_class, game_type_method, 2));
    const auto default_name = env->NewStringUTF("default");
    const auto world_type = default_name
        ? checked_jni(env, env->CallStaticObjectMethod(type_class, world_type_method, default_name))
        : nullptr;
    if (default_name) {
        env->DeleteLocalRef(default_name);
    }
    if (!game_type || !world_type) {
        return false;
    }
    const auto settings = checked_jni(env, env->NewObject(
        settings_class, settings_ctor, static_cast<jlong>(0), game_type, JNI_TRUE, JNI_FALSE, world_type));
    const auto folder_string = env->NewStringUTF(folder.c_str());
    const auto name_string = env->NewStringUTF(name.c_str());
    if (!settings || !folder_string || !name_string) {
        return false;
    }
    env->CallVoidMethod(client, launch_method, folder_string, name_string, settings);
    return !clear_jni_error(env);
}

bool Minecraft::bind_legacy_clear_color(JNIEnv* env) {
    const LocalFrame locals(env);
    if (!locals || !client_class_) {
        return false;
    }
    const JniClassLookup lookup(env, client_class_);
    constexpr struct {
        const char* manager;
        const char* state_name;
        const char* state_type;
        const char* color_name;
        const char* color_type;
        std::array<const char*, 4> channels;
    } profiles[]{
        {"bfl", "l", "Lbfl$d;", "b", "Lbfl$e;", {"a", "b", "c", "d"}},
        {"net.minecraft.client.renderer.GlStateManager", "clearState",
         "Lnet/minecraft/client/renderer/GlStateManager$ClearState;", "color",
         "Lnet/minecraft/client/renderer/GlStateManager$Color;", {"red", "green", "blue", "alpha"}},
    };
    for (const auto& profile : profiles) {
        const auto manager = lookup.find(profile.manager);
        const auto state_field = manager ? field(env, manager, profile.state_name, profile.state_type, true) : nullptr;
        const auto state = state_field ? checked_jni(env, env->GetStaticObjectField(manager, state_field)) : nullptr;
        const auto state_class = state ? checked_jni(env, env->GetObjectClass(state)) : nullptr;
        const auto color_field = state_class ? field(env, state_class, profile.color_name, profile.color_type) : nullptr;
        const auto color = color_field ? checked_jni(env, env->GetObjectField(state, color_field)) : nullptr;
        const auto color_class = color ? checked_jni(env, env->GetObjectClass(color)) : nullptr;
        if (!color_class) {
            continue;
        }
        legacy_clear_color_ = checked_jni(env, env->NewGlobalRef(color));
        if (!legacy_clear_color_) {
            return false;
        }
        for (std::size_t index = 0; index < profile.channels.size(); ++index) {
            legacy_clear_color_fields_[index] = field(env, color_class, profile.channels[index], "F");
        }
        return true;
    }
    return false;
}

bool Minecraft::read_legacy_clear_color(JNIEnv* env, std::array<float, 4>& color) {
    if (!env || env->ExceptionCheck() || (!legacy_clear_color_ && !bind_legacy_clear_color(env))) {
        return false;
    }
    for (std::size_t index = 0; index < color.size(); ++index) {
        const auto id = legacy_clear_color_fields_[index];
        color[index] = id ? env->GetFloatField(legacy_clear_color_, id) : 0.0f;
    }
    return !clear_jni_error(env);
}

bool Minecraft::write_legacy_clear_color(JNIEnv* env, const std::array<float, 4>& color) const {
    if (!env || env->ExceptionCheck() || !legacy_clear_color_) {
        return false;
    }
    for (std::size_t index = 0; index < color.size(); ++index) {
        if (const auto id = legacy_clear_color_fields_[index]) {
            env->SetFloatField(legacy_clear_color_, id, color[index]);
        }
    }
    return !clear_jni_error(env);
}

bool Minecraft::bind_world_raster(JNIEnv* env, GameVersion version, WorldRasterKind kind, WorldRasterBinding& binding) {
    const LocalFrame locals(env);
    if (!locals || !client_class_) {
        return false;
    }
    const JniClassLookup lookup(env, client_class_);
    constexpr auto modern_manager = "com.mojang.blaze3d.platform.GlStateManager";
    constexpr auto modern_cull = "Lcom/mojang/blaze3d/platform/GlStateManager$CullState;";
    constexpr auto modern_depth = "Lcom/mojang/blaze3d/platform/GlStateManager$DepthState;";
    constexpr auto modern_blend = "Lcom/mojang/blaze3d/platform/GlStateManager$BlendState;";
    constexpr auto modern_boolean = "com.mojang.blaze3d.platform.GlStateManager$BooleanState";
    constexpr auto modern_boolean_type = "Lcom/mojang/blaze3d/platform/GlStateManager$BooleanState;";
    struct StateFields {
        const char* state;
        const char* state_type;
        const char* capability;
        const char* function = nullptr;
        const char* write = nullptr;
        const char* source = nullptr;
        const char* destination = nullptr;
        const char* reference = nullptr;
    };
    constexpr struct {
        GameVersion version;
        const char* manager;
        const char* boolean_class;
        const char* capability_type;
        const char* enabled;
        StateFields states[5];
    } profiles[]{
        {GameVersion::legacy, "bfl", "bfl$c", "Lbfl$c;", "b",
         {{"h", "Lbfl$i;", "a"}, {"f", "Lbfl$j;", "a", "c", "b"},
          {"e", "Lbfl$b;", "a", nullptr, nullptr, "b", "c"}, {"b", "Lbfl$c;", nullptr},
          {"a", "Lbfl$a;", "a", "b", nullptr, nullptr, nullptr, "c"}}},
        {GameVersion::legacy, "net.minecraft.client.renderer.GlStateManager",
         "net.minecraft.client.renderer.GlStateManager$BooleanState",
         "Lnet/minecraft/client/renderer/GlStateManager$BooleanState;", "currentState",
         {{"cullState", "Lnet/minecraft/client/renderer/GlStateManager$CullState;", "cullFace"},
          {"depthState", "Lnet/minecraft/client/renderer/GlStateManager$DepthState;", "depthTest", "depthFunc", "maskEnabled"},
          {"blendState", "Lnet/minecraft/client/renderer/GlStateManager$BlendState;", "blend", nullptr, nullptr,
           "srcFactor", "dstFactor"},
          {"lightingState", "Lnet/minecraft/client/renderer/GlStateManager$BooleanState;", nullptr},
          {"alphaState", "Lnet/minecraft/client/renderer/GlStateManager$AlphaState;", "alphaTest", "func",
           nullptr, nullptr, nullptr, "ref"}}},
        {GameVersion::legacy, "net.minecraft.client.renderer.GlStateManager",
         "net.minecraft.client.renderer.GlStateManager$BooleanState",
         "Lnet/minecraft/client/renderer/GlStateManager$BooleanState;", "field_179201_b",
         {{}, {}, {}, {"field_179158_b", "Lnet/minecraft/client/renderer/GlStateManager$BooleanState;", nullptr},
          {"field_179160_a", "Lnet/minecraft/client/renderer/GlStateManager$AlphaState;", "field_179208_a",
           "field_179206_b", nullptr, nullptr, nullptr, "field_179207_c"}}},
        {GameVersion::modern, modern_manager, modern_boolean, modern_boolean_type, "enabled",
         {{"CULL", modern_cull, "enable"}, {"DEPTH", modern_depth, "mode", "func", "mask"},
          {"BLEND", modern_blend, "mode", nullptr, nullptr, "srcRgb", "dstRgb"}, {}}},
        {GameVersion::modern, modern_manager, "com.mojang.blaze3d.platform.GlStateManager$b",
         "Lcom/mojang/blaze3d/platform/GlStateManager$b;", "b",
         {{"CULL", "Lcom/mojang/blaze3d/platform/GlStateManager$e;", "a"},
          {"DEPTH", "Lcom/mojang/blaze3d/platform/GlStateManager$f;", "a", "c", "b"},
          {"BLEND", "Lcom/mojang/blaze3d/platform/GlStateManager$a;", "a", nullptr, nullptr, "b", "c"}, {}}},
        {GameVersion::modern, modern_manager, modern_boolean, modern_boolean_type, "f_84586_",
         {{"f_84069_", modern_cull, "f_84621_"}, {"f_84067_", modern_depth, "f_84626_", "f_84628_", "f_84627_"},
          {"f_84066_", modern_blend, "f_84577_", nullptr, nullptr, "f_84578_", "f_84579_"}, {}}},
    };
    for (const auto& profile : profiles) {
        if (profile.version != version) {
            continue;
        }
        const auto& fields = profile.states[static_cast<std::size_t>(kind)];
        if (!fields.state) {
            continue;
        }
        const auto manager = lookup.find(profile.manager);
        const auto state_field = manager ? field(env, manager, fields.state, fields.state_type, true) : nullptr;
        const auto state = state_field ? checked_jni(env, env->GetStaticObjectField(manager, state_field)) : nullptr;
        const auto state_type = state ? checked_jni(env, env->GetObjectClass(state)) : nullptr;
        if (!state_type) {
            continue;
        }
        const auto capability = fields.capability ? field(env, state_type, fields.capability, profile.capability_type)
                                                  : nullptr;
        const auto value_type = fields.capability ? (capability ? lookup.find(profile.boolean_class) : nullptr)
                                                  : state_type;
        const auto enabled = value_type ? field(env, value_type, profile.enabled, "Z") : nullptr;
        const auto function = fields.function ? field(env, state_type, fields.function, "I") : nullptr;
        const auto write = fields.write ? field(env, state_type, fields.write, "Z") : nullptr;
        const auto source = fields.source ? field(env, state_type, fields.source, "I") : nullptr;
        const auto destination = fields.destination ? field(env, state_type, fields.destination, "I") : nullptr;
        const auto reference = fields.reference ? field(env, state_type, fields.reference, "F") : nullptr;
        if (!enabled && !function && !write && !source && !destination && !reference) {
            continue;
        }
        const auto retained = checked_jni(env, env->NewGlobalRef(state));
        if (!retained) {
            return false;
        }
        binding = {retained, capability, enabled, function, write, source, destination, reference};
        return true;
    }
    return false;
}

bool Minecraft::read_world_test(JNIEnv* env, const WorldRasterBinding& binding) {
    if (!binding.enabled) {
        return false;
    }
    const auto capability = binding.capability ? checked_jni(env, env->GetObjectField(binding.state, binding.capability))
                                               : binding.state;
    if (!capability) {
        return false;
    }
    const bool enabled = env->GetBooleanField(capability, binding.enabled) == JNI_TRUE;
    const bool failed = clear_jni_error(env);
    if (binding.capability) {
        env->DeleteLocalRef(capability);
    }
    return enabled && !failed;
}

void Minecraft::write_world_test(JNIEnv* env, const WorldRasterBinding& binding, bool enabled) {
    if (!binding.enabled) {
        return;
    }
    const auto capability = binding.capability ? checked_jni(env, env->GetObjectField(binding.state, binding.capability))
                                               : binding.state;
    if (capability) {
        env->SetBooleanField(capability, binding.enabled, enabled ? JNI_TRUE : JNI_FALSE);
        if (binding.capability) {
            env->DeleteLocalRef(capability);
        }
    }
}

std::optional<bool> Minecraft::read_world_cull(JNIEnv* env, GameVersion version) {
    if (!env || env->ExceptionCheck() ||
        (!world_cull_.state && !bind_world_raster(env, version, WorldRasterKind::cull, world_cull_))) {
        return std::nullopt;
    }
    return read_world_test(env, world_cull_);
}

std::optional<WorldDepthState> Minecraft::read_world_depth(JNIEnv* env, GameVersion version) {
    if (!env || env->ExceptionCheck() ||
        (!world_depth_.state && !bind_world_raster(env, version, WorldRasterKind::depth, world_depth_))) {
        return std::nullopt;
    }
    const auto& binding = world_depth_;
    const bool test = read_world_test(env, binding);
    const auto function = binding.function ? env->GetIntField(binding.state, binding.function) : 0;
    const bool write = binding.write && env->GetBooleanField(binding.state, binding.write) == JNI_TRUE;
    return clear_jni_error(env) ? std::nullopt : std::optional{WorldDepthState{test, function, write}};
}

bool Minecraft::read_world_blend_enabled(JNIEnv* env, GameVersion version) {
    if (!env || env->ExceptionCheck() ||
        (!world_blend_.state && !bind_world_raster(env, version, WorldRasterKind::blend, world_blend_))) {
        return false;
    }
    return read_world_test(env, world_blend_);
}

std::optional<WorldAlphaState> Minecraft::read_legacy_world_alpha(JNIEnv* env) {
    if (!env || env->ExceptionCheck() ||
        (!world_alpha_.state && !bind_world_raster(env, GameVersion::legacy, WorldRasterKind::alpha, world_alpha_))) {
        return std::nullopt;
    }
    const auto& binding = world_alpha_;
    WorldAlphaState alpha{read_world_test(env, binding), 0, 0.0f};
    if (binding.function) {
        const auto value = env->GetIntField(binding.state, binding.function);
        if (!clear_jni_error(env)) {
            alpha.function = value;
        }
    }
    if (binding.reference) {
        const auto value = env->GetFloatField(binding.state, binding.reference);
        if (!clear_jni_error(env)) {
            alpha.reference = value;
        }
    }
    return alpha;
}

void Minecraft::publish_legacy_world_alpha(JNIEnv* env, const WorldAlphaState& alpha) const {
    const auto& binding = world_alpha_;
    if (!env || env->ExceptionCheck() || !binding.state) {
        return;
    }
    write_world_test(env, binding, alpha.enabled);
    clear_jni_error(env);
    if (binding.function) {
        env->SetIntField(binding.state, binding.function, alpha.function);
        clear_jni_error(env);
    }
    if (binding.reference) {
        env->SetFloatField(binding.state, binding.reference, alpha.reference);
        clear_jni_error(env);
    }
}

bool Minecraft::read_legacy_world_lighting(JNIEnv* env) {
    if (!env || env->ExceptionCheck() ||
        (!world_lighting_.state && !bind_world_raster(env, GameVersion::legacy, WorldRasterKind::lighting, world_lighting_))) {
        return false;
    }
    return read_world_test(env, world_lighting_);
}

void Minecraft::publish_legacy_world_lighting(JNIEnv* env, bool enabled) const {
    if (env && world_lighting_.state && !env->ExceptionCheck()) {
        write_world_test(env, world_lighting_, enabled);
        clear_jni_error(env);
    }
}

bool Minecraft::bind_world_texture_state(JNIEnv* env, GameVersion version) {
    const LocalFrame locals(env, 24);
    if (!locals || !client_class_) {
        return false;
    }
    const JniClassLookup lookup(env, client_class_);
    constexpr auto legacy_manager = "net.minecraft.client.renderer.GlStateManager";
    constexpr auto legacy_array = "[Lnet/minecraft/client/renderer/GlStateManager$TextureState;";
    constexpr auto legacy_boolean = "net.minecraft.client.renderer.GlStateManager$BooleanState";
    constexpr auto legacy_boolean_type = "Lnet/minecraft/client/renderer/GlStateManager$BooleanState;";
    constexpr auto modern_manager = "com.mojang.blaze3d.platform.GlStateManager";
    constexpr struct {
        GameVersion version;
        const char* manager;
        const char* array;
        const char* array_type;
        const char* active;
        const char* name;
        const char* capability = nullptr;
        const char* boolean_class = nullptr;
        const char* boolean_type = nullptr;
        const char* enabled = nullptr;
    } profiles[]{
        {GameVersion::legacy, "bfl", "p", "[Lbfl$r;", "o", "b", "a", "bfl$c", "Lbfl$c;", "b"},
        {GameVersion::legacy, legacy_manager, "textureState", legacy_array, "activeTextureUnit", "textureName",
         "texture2DState", legacy_boolean, legacy_boolean_type, "currentState"},
        {GameVersion::legacy, legacy_manager, "field_179174_p", legacy_array, "field_179162_o", "field_179059_b",
         "field_179060_a", legacy_boolean, legacy_boolean_type, "field_179201_b"},
        {GameVersion::modern, modern_manager, "TEXTURES", "[Lcom/mojang/blaze3d/platform/GlStateManager$TextureState;",
         "activeTexture", "binding"},
        {GameVersion::modern, modern_manager, "TEXTURES", "[Lcom/mojang/blaze3d/platform/GlStateManager$m;",
         "activeTexture", "a"},
    };
    WorldTextureBinding next;
    jclass active_owner = nullptr;
    for (const auto& profile : profiles) {
        if (profile.version != version) {
            continue;
        }
        const auto manager = lookup.find(profile.manager);
        if (!manager) {
            continue;
        }
        const auto active = field(env, manager, profile.active, "I", true);
        const auto array_field = field(env, manager, profile.array, profile.array_type, true);
        if (!array_field) {
            if (!active_owner && active) {
                active_owner = manager;
                next.active = active;
            }
            continue;
        }

        active_owner = active ? manager : nullptr;
        next.active = active;
        next.ready = true;

        const auto array = static_cast<jobjectArray>(checked_jni(env, env->GetStaticObjectField(manager, array_field)));
        if (!array) {
            break;
        }
        const auto size = env->GetArrayLength(array);
        if (clear_jni_error(env)) {
            break;
        }
        jclass record_type = nullptr;
        for (jsize unit = 0; unit < size && unit < static_cast<jsize>(next.records.size()); ++unit) {
            const auto record = checked_jni(env, env->GetObjectArrayElement(array, unit));
            if (!record) {
                continue;
            }
            next.records[unit] = checked_jni(env, env->NewGlobalRef(record));
            if (!record_type) {
                record_type = checked_jni(env, env->GetObjectClass(record));
            }
            env->DeleteLocalRef(record);
        }
        if (record_type) {
            next.name = field(env, record_type, profile.name, "I");
            if (profile.capability) {
                next.capability = field(env, record_type, profile.capability, profile.boolean_type);
                const auto boolean_type = next.capability ? lookup.find(profile.boolean_class) : nullptr;
                next.enabled = boolean_type ? field(env, boolean_type, profile.enabled, "Z") : nullptr;
            }
        }
        break;
    }
    if (active_owner) {
        next.manager = static_cast<jclass>(checked_jni(env, env->NewGlobalRef(active_owner)));
    }
    next.ready = next.ready || next.manager;
    world_texture_ = next;
    return next.ready;
}

WorldTextureState Minecraft::read_world_texture_state(JNIEnv* env, GameVersion version) {
    WorldTextureState textures;
    if (!env || env->ExceptionCheck() || (!world_texture_.ready && !bind_world_texture_state(env, version))) {
        return textures;
    }
    const auto& binding = world_texture_;
    for (std::size_t unit = 0; unit < binding.records.size(); ++unit) {
        const auto record = binding.records[unit];
        if (!record) {
            continue;
        }
        if (binding.capability) {
            const auto enabled = checked_jni(env, env->GetObjectField(record, binding.capability));
            if (enabled) {
                if (binding.enabled) {
                    const auto value = env->GetBooleanField(enabled, binding.enabled);
                    if (!clear_jni_error(env)) {
                        textures.enabled[unit] = value == JNI_TRUE;
                    }
                }
                env->DeleteLocalRef(enabled);
            }
        }
        if (binding.name) {
            const auto value = env->GetIntField(record, binding.name);
            if (!clear_jni_error(env)) {
                textures.names[unit] = value;
            }
        }
    }
    if (binding.manager && binding.active) {
        const auto value = env->GetStaticIntField(binding.manager, binding.active);
        if (!clear_jni_error(env)) {
            textures.active_unit = value;
        }
    }
    return textures;
}

void Minecraft::publish_world_texture_state(JNIEnv* env, const WorldTextureState& textures) const {
    if (!env || env->ExceptionCheck()) {
        return;
    }
    const auto& binding = world_texture_;
    for (std::size_t unit = 2; unit < binding.records.size(); ++unit) {
        const auto record = binding.records[unit];
        if (!record) {
            continue;
        }
        const auto value = textures.enabled[unit];
        if (binding.capability && (value == 0 || value == 1)) {
            const auto enabled = checked_jni(env, env->GetObjectField(record, binding.capability));
            if (enabled) {
                if (binding.enabled) {
                    env->SetBooleanField(enabled, binding.enabled, value == 1 ? JNI_TRUE : JNI_FALSE);
                    clear_jni_error(env);
                }
                env->DeleteLocalRef(enabled);
            }
        }
        if (binding.name) {
            env->SetIntField(record, binding.name, textures.names[unit]);
            clear_jni_error(env);
        }
    }
    if (binding.manager && binding.active) {
        env->SetStaticIntField(binding.manager, binding.active, 0);
        clear_jni_error(env);
    }
}

void Minecraft::publish_world_blend(JNIEnv* env, const WorldBlendState& blend) const {
    const auto& binding = world_blend_;
    if (!env || !binding.state || env->ExceptionCheck()) {
        return;
    }
    write_world_test(env, binding, blend.enabled);
    clear_jni_error(env);
    if (binding.source) {
        env->SetIntField(binding.state, binding.source, blend.source);
        clear_jni_error(env);
    }
    if (binding.destination) {
        env->SetIntField(binding.state, binding.destination, blend.destination);
        clear_jni_error(env);
    }
}

void Minecraft::publish_world_cull(JNIEnv* env, bool enabled) const {
    if (env && world_cull_.state && !env->ExceptionCheck()) {
        write_world_test(env, world_cull_, enabled);
        clear_jni_error(env);
    }
}

bool Minecraft::publish_world_depth(JNIEnv* env, const WorldDepthState& depth) const {
    if (!env || !world_depth_.state || env->ExceptionCheck()) {
        return false;
    }
    const auto& binding = world_depth_;
    write_world_test(env, binding, depth.test);
    bool failed = clear_jni_error(env);
    if (binding.function) {
        env->SetIntField(binding.state, binding.function, depth.function);
        failed |= clear_jni_error(env);
    }
    if (binding.write) {
        env->SetBooleanField(binding.state, binding.write, depth.write ? JNI_TRUE : JNI_FALSE);
        failed |= clear_jni_error(env);
    }
    return !failed;
}

std::optional<uint32_t> Minecraft::main_framebuffer(JNIEnv* env) const {
    if (!main_render_target_) {
        return std::nullopt;
    }
    if (!env || env->ExceptionCheck() || !framebuffer_supported(env) || !framebuffer_id_) {
        return 0u;
    }
    const LocalFrame locals(env);
    if (!locals) {
        return 0u;
    }
    const auto target = current_render_target(env, main_render_target_);
    if (!target) {
        return 0u;
    }
    const auto framebuffer = env->GetIntField(target, framebuffer_id_);
    return clear_jni_error(env) || framebuffer <= 0 ? 0u : static_cast<uint32_t>(framebuffer);
}

HudView Minecraft::hud_view(JNIEnv* env, bool require_camera) {
    const bool camera_bound = require_camera && camera_entity_ != nullptr;
    if (!env || (!camera_bound && !current_screen_) || env->ExceptionCheck()) {
        return HudView::game;
    }
    const LocalFrame locals(env);
    if (!locals) {
        return HudView::game;
    }
    const auto client = env->GetStaticObjectField(client_class_, instance_);
    if (clear_jni_error(env)) {
        return HudView::game;
    }
    if (!client) {
        return camera_bound ? HudView::hidden : HudView::game;
    }
    if (camera_bound) {
        const auto camera = env->GetObjectField(client, camera_entity_);
        if (clear_jni_error(env)) {
            return HudView::game;
        }
        if (!camera) {
            return HudView::hidden;
        }
    }
    if (!current_screen_) {
        return HudView::game;
    }
    const auto screen = env->GetObjectField(client, current_screen_);
    if (clear_jni_error(env) || !screen) {
        return HudView::game;
    }
    const auto chat = is_chat_screen(env, screen);
    if (!chat) {
        return HudView::game;
    }
    return *chat ? HudView::chat : camera_bound ? HudView::hidden : HudView::game;
}

std::optional<bool> Minecraft::is_chat_screen(JNIEnv* env, jobject screen) {
    if (!chat_class_) {
        const auto type = JniClassLookup(env, client_class_).find(chat_class_name_);
        if (!type) {
            return std::nullopt;
        }
        chat_class_ = static_cast<jclass>(env->NewGlobalRef(type));
        if (clear_jni_error(env) || !chat_class_) {
            return std::nullopt;
        }
    }
    const bool matches = env->IsInstanceOf(screen, chat_class_) != JNI_FALSE;
    return clear_jni_error(env) ? std::nullopt : std::optional<bool>(matches);
}

std::optional<int32_t> Minecraft::gui_tick(JNIEnv* env, jobject client) {
    if (!gui_) {
        return std::nullopt;
    }
    const auto gui = env->GetObjectField(client, gui_);
    if (clear_jni_error(env) || !gui) {
        return std::nullopt;
    }
    if (!gui_tick_) {
        const auto type = checked_jni(env, env->GetObjectClass(gui));
        if (!type) {
            return std::nullopt;
        }
        gui_tick_ = legacy_
            ? alias_field(env, type, {{"n", "I"}, {"updateCounter", "I"}, {"field_73837_f", "I"},
                                      {gui_tick_name_ ? gui_tick_name_ : "n", "I"}})
            : alias_field(env, type, {{"am", "I"}, {"tickCount", "I"},
                                      {gui_tick_name_ ? gui_tick_name_ : "am", "I"}});
        if (!gui_tick_) {
            return std::nullopt;
        }
    }
    const auto tick = env->GetIntField(gui, gui_tick_);
    return clear_jni_error(env) ? std::nullopt : std::optional<int32_t>(tick);
}

std::optional<int32_t> Minecraft::hud_gui_tick(JNIEnv* env) {
    if (!gui_) {
        return std::nullopt;
    }
    const LocalFrame refs(env, 3);
    if (!refs) {
        return std::nullopt;
    }
    const auto client = world_view_client_ ? world_view_client_
                                          : checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
    return client ? gui_tick(env, client) : std::nullopt;
}

std::optional<int32_t> Minecraft::hud_display_dimension(JNIEnv* env, bool width) const {
    const auto axis = width ? display_width_ : display_height_;
    if ((!display_window_ && !display_width_ && !display_height_) || !env || env->ExceptionCheck()) {
        return std::nullopt;
    }
    // A bound legacy bridge needs no window lookup for either axis.
    if (!display_window_ && !axis) {
        return 0;
    }
    const LocalFrame refs(env, 2);
    if (!refs) {
        return std::nullopt;
    }
    const auto client = env->GetStaticObjectField(client_class_, instance_);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!client) {
        return 0;
    }
    const auto owner = display_window_ ? env->GetObjectField(client, display_window_) : client;
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!owner || !axis) {
        return 0;
    }
    const auto size = env->GetIntField(owner, axis);
    return clear_jni_error(env) ? std::nullopt : std::optional<int32_t>(size);
}

std::optional<std::array<float, 2>> Minecraft::world_outline_size(JNIEnv* env, GameVersion version) const {
    if (!env || !client_class_ || !instance_ || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame refs(env, 12);
    if (!refs) {
        return std::nullopt;
    }
    const auto client = world_view_client_ ? world_view_client_
                                          : checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
    if (!client) {
        return std::nullopt;
    }
    const JniClassLookup lookup(env, client_class_);
    const auto extents = [](double width, double height) -> std::optional<std::array<float, 2>> {
        const std::array sizes{static_cast<float>(width), static_cast<float>(height)};
        if (sizes[0] > 0.0f && sizes[1] > 0.0f && std::isfinite(sizes[0]) && std::isfinite(sizes[1])) {
            return sizes;
        }
        return std::nullopt;
    };
    if (version == GameVersion::modern) {
        const auto window = display_window_ ? checked_jni(env, env->GetObjectField(client, display_window_)) : nullptr;
        if (!window) {
            return std::nullopt;
        }
        if (const auto type = lookup.find("fey"); type && env->IsInstanceOf(window, type)) {
            const auto width = field(env, type, "u", "I");
            const auto height = field(env, type, "v", "I");
            if (width && height) {
                const auto x = env->GetIntField(window, width);
                if (clear_jni_error(env)) return std::nullopt;
                const auto y = env->GetIntField(window, height);
                return clear_jni_error(env) ? std::nullopt : extents(x, y);
            }
        }
        // The window framebuffer fields move from o/p to q/r and finally
        // s/t across the captured modern selectors. They are already bound
        // during host discovery, so use those IDs before version-specific
        // GUI scaling methods.
        if (display_width_ && display_height_) {
            const auto x = env->GetIntField(window, display_width_);
            if (clear_jni_error(env)) return std::nullopt;
            const auto y = env->GetIntField(window, display_height_);
            return clear_jni_error(env) ? std::nullopt : extents(x, y);
        }
        const auto type = checked_jni(env, env->GetObjectClass(window));
        if (!type) {
            return std::nullopt;
        }
        const auto axis = [&](const char* short_name, const char* named) {
            const auto method = world_entities::get_method(env, type, short_name, "()I");
            return method ? method : world_entities::get_method(env, type, named, "()I");
        };
        const auto width = axis("o", "getGuiScaledWidth");
        const auto height = axis("p", "getGuiScaledHeight");
        if (!width || !height) {
            return std::nullopt;
        }
        const auto x = env->CallIntMethod(window, width);
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        const auto y = env->CallIntMethod(window, height);
        return clear_jni_error(env) ? std::nullopt : extents(x, y);
    }

    const auto obfuscated = lookup.find("avr");
    const auto type = obfuscated ? obfuscated : lookup.find("net.minecraft.client.gui.ScaledResolution");
    if (!type) {
        return std::nullopt;
    }
    const bool needs_dimensions = host_selection() == 13;
    const auto create = world_entities::get_method(env, type, "<init>",
        needs_dimensions ? "(Lave;II)V" : "(Lave;)V");
    if (!create) return std::nullopt;
    jobject resolution = nullptr;
    if (needs_dimensions) {
        const auto width = hud_display_dimension(env, true);
        const auto height = hud_display_dimension(env, false);
        if (!width || !height || *width <= 0 || *height <= 0) return std::nullopt;
        resolution = checked_jni(env, env->NewObject(type, create, client, *width, *height));
    } else {
        resolution = checked_jni(env, env->NewObject(type, create, client));
    }
    if (!resolution) {
        return std::nullopt;
    }
    const auto scaled_axis = [&](const char* short_name, const char* mapped, const char* srg) {
        const auto method = world_entities::get_method(env, type, obfuscated ? short_name : mapped, "()D");
        return method || obfuscated ? method : world_entities::get_method(env, type, srg, "()D");
    };
    const auto width = scaled_axis("c", "getScaledWidth_double", "func_78327_c");
    const auto height = scaled_axis("d", "getScaledHeight_double", "func_78324_d");
    if (!width || !height) {
        return std::nullopt;
    }
    const auto x = env->CallDoubleMethod(resolution, width);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    const auto y = env->CallDoubleMethod(resolution, height);
    return clear_jni_error(env) ? std::nullopt : extents(x, y);
}

std::optional<PanelHostState> Minecraft::panel_host_state(JNIEnv* env, bool check_phase_references) {
    const LocalFrame locals(env);
    if (!locals || !current_screen_) {
        return std::nullopt;
    }
    const auto client = env->GetStaticObjectField(client_class_, instance_);
    if (clear_jni_error(env) || !client) {
        return std::nullopt;
    }
    const auto screen = env->GetObjectField(client, current_screen_);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    PanelHostState state{screen != nullptr, screen && is_chat_screen(env, screen).value_or(false), false};
    if (check_phase_references) {
        const auto has_object = [&](jfieldID id) {
            const auto object = id ? env->GetObjectField(client, id) : nullptr;
            return !clear_jni_error(env) && object;
        };
        state.phase_ready = has_object(player_) && has_object(world_) && has_object(settings_);
    }
    return state;
}

bool Minecraft::set_panel_cursor(JNIEnv* env, GameVersion version, bool capture) {
    const LocalFrame locals(env);
    if (!locals) {
        return false;
    }
    const auto client = env->GetStaticObjectField(client_class_, instance_);
    return !clear_jni_error(env) && client && opendrip::set_panel_cursor(env, client, version, capture);
}

std::optional<Minecraft::ViewOverrideHost> Minecraft::view_override_host(JNIEnv* env) const {
    const auto client = checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
    if (!client) {
        return std::nullopt;
    }
    const auto screen = env->GetObjectField(client, current_screen_);
    if (clear_jni_error(env) || screen) {
        return std::nullopt;
    }
    const auto world = checked_jni(env, env->GetObjectField(client, world_));
    const auto player = checked_jni(env, env->GetObjectField(client, player_));
    const auto settings = checked_jni(env, env->GetObjectField(client, settings_));
    const auto camera = checked_jni(env, env->GetObjectField(client, camera_entity_));
    return world && player && settings && camera
        ? std::optional(ViewOverrideHost{client, world, settings, camera}) : std::nullopt;
}

namespace {

ViewRotation interpolate_view(const LegacyViewOverrideAngles& angles, float partial) {
    return {angles.previous_yaw + (angles.yaw - angles.previous_yaw) * partial,
            angles.previous_pitch + (angles.pitch - angles.previous_pitch) * partial};
}

}

void Minecraft::update_view_override(JNIEnv* env, bool requested, bool configured) {
    if (!view_override_world_pass_) {
        return;
    }
    end_view_override_pass();
    if (!requested) {
        stop_view_override(env, configured);
        return;
    }
    const LocalFrame locals(env);
    const auto host = locals ? view_override_host(env) : std::nullopt;
    if (!host) {
        stop_view_override(env, configured);
        return;
    }
    if (view_override_active() && env->IsSameObject(host->settings, view_override_settings_) &&
        env->IsSameObject(host->camera, view_override_camera_) && env->IsSameObject(host->world, view_override_world_)) {
        return;
    }
    if (!stop_view_override(env)) {
        return;
    }
    const auto frame = view_override_inputs_.sample(env, host->client, host->settings, host->camera);
    if (!frame) {
        return;
    }
    const auto physical = interpolate_view(frame->camera, frame->partial);
    if (!std::isfinite(physical.yaw) || !std::isfinite(physical.pitch)) {
        return;
    }
    const auto camera = checked_jni(env, env->NewGlobalRef(host->camera));
    const auto settings = camera ? checked_jni(env, env->NewGlobalRef(host->settings)) : nullptr;
    const auto world = settings ? checked_jni(env, env->NewWeakGlobalRef(host->world)) : nullptr;
    if (!world) {
        env->DeleteGlobalRef(settings);
        env->DeleteGlobalRef(camera);
        return;
    }
    view_override_.activate(physical);
    view_override_transform_.begin();
    view_override_camera_ = camera;
    view_override_settings_ = settings;
    view_override_world_ = world;
    view_override_saved_mode_ = frame->perspective;
    if (!view_override_inputs_.set_perspective(env, settings, 1)) {
        stop_view_override(env);
    }
}

void Minecraft::add_view_motion(int32_t x, int32_t y) noexcept {
    if (view_override_active()) {
        view_override_.add_motion(x, y);
    }
}

bool Minecraft::add_view_wheel(int32_t delta, bool enabled) noexcept {
    return view_override_active() && view_override_distance_.add_wheel(delta, enabled);
}

void Minecraft::reset_view_distance() noexcept {
    view_override_distance_.reset();
}

void Minecraft::begin_view_override_pass(JNIEnv* env, bool allowed, bool configured,
                                        const OpenDripJvmViewDistanceV1* distance) {
    if (!view_override_active()) {
        return;
    }
    end_view_override_pass();
    const LocalFrame locals(env);
    const auto host = allowed && locals ? view_override_host(env) : std::nullopt;
    if (!host) {
        stop_view_override(env, configured);
        return;
    }
    if (!env->IsSameObject(host->settings, view_override_settings_) ||
        !env->IsSameObject(host->camera, view_override_camera_) || !env->IsSameObject(host->world, view_override_world_)) {
        stop_view_override(env);
        return;
    }
    view_override_transform_.rearm();
    view_override_frame_ = view_override_inputs_.sample(env, host->client, host->settings, host->camera);
    if (view_override_frame_ && !view_distances_sampled_) {
        const auto distances = view_override_inputs_.sample_distances(env, client_class_, host->world, host->camera,
            *view_override_frame_, view_override_.display(), distance ? distance->multiplier : 1.0f,
            !distance || distance->bypass_obstruction != 0, view_override_distance_);
        if (distances) {
            view_distances_ = distances;
        }
        view_distances_sampled_ = true;
    }
}

void Minecraft::replay_view_override_camera(JNIEnv* env, jobject renderer, jmethodID setup_camera, jfloat partial) {
    const auto previous = std::exchange(view_override_frame_, std::nullopt);
    const LocalFrame locals(env, 8);
    const auto host = locals && view_override_active() ? view_override_host(env) : std::nullopt;
    if (host && env->IsSameObject(host->settings, view_override_settings_) &&
        env->IsSameObject(host->camera, view_override_camera_) && env->IsSameObject(host->world, view_override_world_)) {
        view_override_frame_ = view_override_inputs_.sample(env, host->client, host->settings, host->camera);
        if (view_override_frame_) {
            view_override_frame_->partial = partial;
            // A second camera setup reopens matching without resetting per-frame writes or distances.
            view_override_transform_.rearm();
        }
    }
    env->CallVoidMethod(renderer, setup_camera, partial, jint{0});
    view_override_frame_ = previous;
}

ViewTranslationMatch Minecraft::match_view_translation(float x, float y, float z) noexcept {
    return view_override_transform_.translate(x, y, z, view_distances_);
}

std::optional<ViewRotationMatch> Minecraft::match_view_rotation(JNIEnv* env, float angle, float x, float y) {
    const auto angles = view_override_inputs_.read_angles(env, view_override_camera_);
    if (!angles || !view_override_frame_) {
        return std::nullopt;
    }
    const auto host = interpolate_view(*angles, view_override_frame_->partial);
    const auto match = view_override_transform_.rotate(angle, x, y, host, view_override_.physical());
    if (match && match->physical_angle) {
        view_override_inputs_.set_angle(env, view_override_camera_, match->axis, *match->physical_angle);
    }
    return match;
}

ViewRotation Minecraft::update_view_display(JNIEnv* env, ViewRotationAxis axis, bool clamp_pitch) {
    if (world_view_settings_ && view_override_.has_pending_motion(axis)) {
        if (const auto sensitivity = world_view_sensitivity_.read(env, GameVersion::legacy, world_view_settings_)) {
            return view_override_.update_display(axis, *sensitivity, clamp_pitch);
        }
    }
    return view_override_.display();
}

void Minecraft::sync_view_renderer(JNIEnv* env, std::optional<ViewRotationAxis> axis) {
    const LocalFrame locals(env, 1);
    if (locals) {
        const auto client = checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
        const auto display = view_override_.display();
        view_override_inputs_.set_renderer_angles(env, client, display, axis);
        if (axis) {
            view_override_inputs_.set_terrain_angle(env, client, *axis,
                *axis == ViewRotationAxis::yaw ? display.yaw : display.pitch);
        }
    }
}

void Minecraft::end_view_override_pass() noexcept {
    view_override_frame_.reset();
}

void Minecraft::finish_view_override_frame() noexcept {
    if (view_override_active()) {
        view_override_transform_.begin();
        view_distances_sampled_ = false;
    }
}

bool Minecraft::stop_view_override(JNIEnv* env, bool restore_terrain) {
    if (!view_override_active()) {
        return true;
    }
    const auto physical = view_override_.physical();
    const bool angles = view_override_inputs_.set_angles(env, view_override_camera_,
        {physical.yaw, physical.pitch, physical.yaw, physical.pitch});
    const LocalFrame locals(env, 2);
    if (!locals) {
        return false;
    }
    const auto client = env->GetStaticObjectField(client_class_, instance_);
    const bool client_read = !clear_jni_error(env);
    bool terrain = true;
    if (restore_terrain && client_read && client && camera_entity_) {
        const auto camera = checked_jni(env, env->GetObjectField(client, camera_entity_));
        if (camera && env->IsSameObject(camera, view_override_camera_)) {
            const bool yaw = view_override_inputs_.set_terrain_angle(env, client, ViewRotationAxis::yaw, physical.yaw);
            const bool pitch = view_override_inputs_.set_terrain_angle(env, client, ViewRotationAxis::pitch, physical.pitch);
            terrain = yaw && pitch;
        }
    }
    const bool renderer = client_read && view_override_inputs_.set_renderer_angles(env, client, physical);
    const bool mode = view_override_inputs_.set_perspective(env, view_override_settings_, view_override_saved_mode_);
    if (!angles || !terrain || !renderer || !mode) {
        return false;
    }
    env->DeleteGlobalRef(view_override_settings_);
    env->DeleteGlobalRef(view_override_camera_);
    env->DeleteWeakGlobalRef(view_override_world_);
    view_override_settings_ = view_override_camera_ = nullptr;
    view_override_world_ = nullptr;
    end_view_override_pass();
    view_distances_.reset();
    view_distances_sampled_ = false;
    view_override_transform_.end();
    view_override_.reset();
    reset_view_distance();
    return true;
}

namespace {

void clear_world_reference(JNIEnv* env, jweak& world) {
    if (world) {
        env->DeleteWeakGlobalRef(world);
        world = nullptr;
    }
}

uint64_t scheduled_clock_millis() noexcept {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

}

bool Minecraft::HudSampleIdentity::matches(JNIEnv* env, const HudSampleHost& host) const {
    return world && player && env->IsSameObject(world, host.world) && env->IsSameObject(player, host.player);
}

bool Minecraft::HudSampleIdentity::capture(JNIEnv* env, const HudSampleHost& host) {
    world = env->NewWeakGlobalRef(host.world);
    if (!clear_jni_error(env) && world) {
        player = env->NewWeakGlobalRef(host.player);
        if (!clear_jni_error(env) && player) {
            return true;
        }
    }
    clear(env);
    return false;
}

void Minecraft::HudSampleIdentity::clear(JNIEnv* env) {
    clear_world_reference(env, world);
    clear_world_reference(env, player);
}

std::optional<Minecraft::HudSampleHost> Minecraft::hud_sample_host(JNIEnv* env) const {
    if (!client_class_ || !instance_ || !world_ || !player_) {
        return std::nullopt;
    }
    const auto client = checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
    const auto world = client ? checked_jni(env, env->GetObjectField(client, world_)) : nullptr;
    const auto player = world ? checked_jni(env, env->GetObjectField(client, player_)) : nullptr;
    return player ? std::optional(HudSampleHost{client, world, player}) : std::nullopt;
}

jobject Minecraft::hud_sample_settings(JNIEnv* env, const HudSampleHost& host) const {
    return settings_ ? checked_jni(env, env->GetObjectField(host.client, settings_)) : nullptr;
}

bool Minecraft::hud_host_available(JNIEnv* env) const {
    const LocalFrame refs(env);
    const auto host = refs ? hud_sample_host(env) : std::nullopt;
    return host && hud_sample_settings(env, *host);
}

bool Minecraft::input_screen_closed(JNIEnv* env) const {
    const LocalFrame refs(env);
    if (!refs || !current_screen_) {
        return false;
    }
    const auto client = checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
    if (!client) {
        return false;
    }
    const auto screen = env->GetObjectField(client, current_screen_);
    return !clear_jni_error(env) && !screen;
}

void Minecraft::refresh_inventory_counts(JNIEnv* env, GameVersion version, HudInventoryHint* hint, bool depth_stage) {
    if (!hint || !hint->watched_effect_substring) {
        return;
    }
    if (depth_stage) {
        if (world_frame_available()) {
            hint->counts = read_hud_inventory(env, version, client_class_, world_view_player_sample_,
                                              *hint->watched_effect_substring, hint->counts);
        }
        return;
    }
    const LocalFrame locals(env);
    const auto host = locals ? hud_sample_host(env) : std::nullopt;
    if (!host || !hud_sample_settings(env, *host)) {
        return;
    }
    world_entities::EntitySample live_player(host->player);
    hint->counts = read_hud_inventory(env, version, client_class_, live_player,
                                      *hint->watched_effect_substring, hint->counts);
    live_player.clear_references(env);
}

void Minecraft::refresh_radar(JNIEnv* env, GameVersion version, HudRadar* radar,
                             const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster,
                             const HudPlayerExclusions* exclusions, float partial) {
    if (!radar || !radar->settings.enabled || !world_view_world_ || !world_view_player_ || !world_view_settings_) {
        return;
    }
    radar_reader_.sample(env, version, client_class_, world_view_player_sample_, partial, radar->settings,
                         policy, roster, exclusions, radar->points, world_entities_);
}

std::optional<HudRadarView> Minecraft::radar_view(JNIEnv* env, GameVersion version, float partial) {
    return radar_reader_.view(env, version, client_class_, world_view_player_sample_, partial);
}

void Minecraft::refresh_player_exclusions(JNIEnv* env, GameVersion version, const PlayerExclusionRules& rules,
                                           HudPlayerExclusions& exclusions) {
    const LocalFrame locals(env);
    if (!locals) {
        exclusions.clear_frame();
        return;
    }
    if (!world_view_world_ || !world_view_player_ || !world_view_settings_) {
        return;
    }
    const auto client = rules.require_roster ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_))
                                            : nullptr;
    if (rules.require_roster && !client) {
        return;
    }
    sample_hud_player_exclusions(env, version, client_class_, client, world_entities_, world_view_player_,
                                 rules, exclusions);
}

jobject Minecraft::radar_target_player(JNIEnv* env, GameVersion version) const {
    return current_screen_ && world_view_interaction_allowed_
        ? opendrip::radar_target_player(env, version, client_class_, world_view_client_)
        : nullptr;
}

std::optional<TrackedAssociationHostSnapshot> Minecraft::sample_tracked_association(
    JNIEnv* env, GameVersion version, const TrackedAssociationOptions& options,
    const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster,
    const HudPlayerExclusions* exclusions, TrackedAssociation* phase6, TrackedAssociationFrame& frame,
    const std::function<bool()>& attack_active, float partial) {
    const auto client = current_screen_ ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
    if (!client) {
        return std::nullopt;
    }
    const auto screen = env->GetObjectField(client, current_screen_);
    if (clear_jni_error(env) || screen) {
        frame.interaction_allowed = false;
        return std::nullopt;
    }
    if (!world_view_world_ || !world_view_player_ || !world_view_settings_) {
        return std::nullopt;
    }
    frame.world_available = frame.player_available = frame.settings_available = true;
    const TrackedAssociationHostSnapshot host{client, world_view_player_, &world_view_player_sample_,
                                              world_view_settings_, &world_view_sensitivity_};
    if (phase6) {
        run_tracked_association_phase6(env, version, client_class_, host, world_entities_, options, policy, roster,
                                      exclusions, frame, attack_active, partial,
                                      view_override_active() ? &view_override_ : nullptr, *phase6);
    }
    return host;
}

world_entities::EntitySample* Minecraft::tracked_association_turn_target(
    JNIEnv* env, GameVersion version, int32_t target_mode, int32_t candidate_id) {
    return read_tracked_association_turn_target(env, version, client_class_, world_entities_, target_mode, candidate_id);
}

std::optional<TrackedAssociationTurnInput> Minecraft::sample_tracked_association_turn(
    JNIEnv* env, GameVersion version, const TrackedAssociationHostSnapshot& host, world_entities::EntitySample& target,
    int32_t point_mode, float partial) const {
    return host.local_player ? read_tracked_association_turn_inputs(env, version, client_class_, *host.local_player,
                                                                    target, point_mode, partial) : std::nullopt;
}

bool Minecraft::apply_tracked_association_turn(JNIEnv* env, GameVersion version, const TrackedAssociationHostSnapshot& host,
                                             float mouse_x, float mouse_y) {
    const bool applied = apply_tracked_association_entity_turn(env, version, host.player, mouse_x, mouse_y,
        view_override_active() ? &view_override_ : nullptr);
    if (applied) {
        world_view_player_sample_.clear_angles();
    }
    return applied;
}

void Minecraft::sample_secondary_association(JNIEnv* env, GameVersion version, const SecondaryAssociationPolicy& policy,
                                            std::optional<int32_t> tick,
                                            const OpenDripJvmHudRadarPolicyV1& radar, const HudRadarRosterState& roster,
                                            const HudPlayerExclusions* exclusions, bool allowed, bool manual_attack,
                                            int32_t higher_priority_id, int32_t lower_priority_id,
                                            SecondaryAssociation& association, Module35& sprint,
                                            std::optional<bool>& frame_sprinting, ScheduledWindowEvents* window_events,
                                            ScheduledWindowRoute& window_route, bool* pressed) {
    if (pressed) *pressed = false;
    if (!association.accept_tick(tick)) {
        return;
    }
    const LocalFrame locals(env, 24);
    const auto client = locals ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
    const auto player = world_view_player_;
    const auto settings = world_view_settings_;
    if (!client || !world_view_world_ || !player || !settings || !current_screen_) {
        association.clear_frame();
        return;
    }
    const auto screen = env->GetObjectField(client, current_screen_);
    if (clear_jni_error(env)) {
        association.clear_frame();
        return;
    }
    SecondaryAssociationReadiness frame;
    frame.interaction = allowed && !screen;
    frame.manual_attack = manual_attack;
    if (!read_secondary_association_readiness(env, version, client_class_, client, player, policy, frame)) {
        association.clear_frame();
        return;
    }
    if (!association.ready(policy, frame)) {
        return;
    }
    const auto selection = read_secondary_association_selection(env, version, client_class_, world_entities_, player,
                                                                 policy.selection, radar, roster, exclusions);
    if (!selection) {
        association.clear_frame();
        return;
    }
    if (!association.publish(policy, *selection, higher_priority_id, lower_priority_id)) {
        return;
    }
    if (policy.wait_for_descent && !association.has_ground_or_mount()) {
        Module35Inputs inputs(env, version, client_class_, player, settings, &frame_sprinting);
        const auto host = inputs.host();
        if (host.sprinting(host.context)) {
            sprint.pause_for_secondary_attack(host);
        }
    }
    const bool can_schedule = window_events && window_events->reserve_additional(1);
    const bool sent = can_schedule && window_route.available();
    if (sent) {
        window_route.press_secondary_association();
        if (pressed) *pressed = true;
    }
    const auto delay = association.finish_publication();
    if (can_schedule && !window_events->enqueue({scheduled_clock_millis() + delay, VK_LBUTTON, false, 1,
                                                  WindowEventOwner::secondary_association})) {
        window_route.release_secondary_association();
    }
}

void Minecraft::reset_blocking_axe() noexcept {
    blocking_axe_.reset();
    reset_blocking_axe_hold();
    blocking_axe_buckets_.reset();
    blocking_axe_selection_.reset();
}

void Minecraft::post_blocking_axe_hold(BlockingAxeHoldAction action) const noexcept {
    if (action != BlockingAxeHoldAction::none) {
        post_right_button(reinterpret_cast<HWND>(blocking_axe_hold_window_), action == BlockingAxeHoldAction::down);
    }
}

void Minecraft::reset_blocking_axe_hold() noexcept {
    post_blocking_axe_hold(blocking_axe_hold_.reset());
}

void Minecraft::set_blocking_axe_hold_window(uintptr_t window) noexcept {
    if (window != blocking_axe_hold_window_) {
        reset_blocking_axe_hold();
        blocking_axe_hold_window_ = window;
    }
}

void Minecraft::sample_blocking_axe(JNIEnv* env, GameVersion version, std::optional<int32_t> tick,
                                    const BlockingAxeOptions* options,
                                    const BlockingAxeBucketOptions* buckets, const BlockingAxeSelectionOptions* selection,
                                    std::optional<int32_t> hold_duration_ms, ScheduledWindowEvents& window_events,
                                    const OpenDripJvmHudRadarPolicyV1& radar, const HudRadarRosterState& roster,
                                    const HudPlayerExclusions* exclusions, bool allowed, bool interlocked) {
    const LocalFrame locals(env, 64);
    const auto client = locals ? world_view_client_ : nullptr;
    const auto world = world_view_world_;
    const auto player = world_view_player_;
    if (!client || !world || !player || !tick) {
        clear_world_reference(env, blocking_axe_world_);
        blocking_axe_tick_.reset();
        reset_blocking_axe();
        return;
    }
    if (!blocking_axe_world_ || !env->IsSameObject(blocking_axe_world_, world)) {
        if (blocking_axe_world_) {
            reset_blocking_axe();
        }
        clear_world_reference(env, blocking_axe_world_);
        blocking_axe_tick_.reset();
        blocking_axe_world_ = checked_jni(env, env->NewWeakGlobalRef(world));
        if (!blocking_axe_world_) {
            return;
        }
    }
    if (*tick == blocking_axe_tick_.value_or(0)) {
        return;
    }
    blocking_axe_tick_ = tick;
    if (!current_screen_ || !world_view_settings_) {
        reset_blocking_axe();
        return;
    }
    const auto screen = env->GetObjectField(client, current_screen_);
    if (clear_jni_error(env)) {
        reset_blocking_axe();
        return;
    }
    if (!allowed || screen) {
        blocking_axe_.clear();
        post_blocking_axe_hold(blocking_axe_hold_.release());
        blocking_axe_selection_.clear_attack();
        return;
    }
    if (interlocked) {
        reset_blocking_axe();
        return;
    }
    if (hold_duration_ms || blocking_axe_hold_.held() || blocking_axe_hold_.press_age() != -1) {
        BlockingAxeHoldInputs hold(env, version, client_class_, player);
        if (!hold.inventory_available()) {
            reset_blocking_axe();
            return;
        }
        if (hold_duration_ms) {
            post_blocking_axe_hold(blocking_axe_hold_.step(*hold_duration_ms, hold.queries()));
        }
    }
    if (sample_blocking_axe_buckets(env, version, client, player,
            buckets ? *buckets : BlockingAxeBucketOptions{}, window_events)) {
        return;
    }
    if (options) {
        const auto input = read_blocking_axe(env, version, client_class_, world_entities_, player,
                                             *options, radar, roster, exclusions);
        if (input) {
            auto updated = blocking_axe_;
            if (const auto slot = updated.apply(input->decision, input->selected_slot);
                slot && !write_blocking_axe_slot(env, *input, *slot)) {
                blocking_axe_.clear();
                return;
            }
            blocking_axe_ = updated;
            if (blocking_axe_.active()) {
                return;
            }
        } else {
            blocking_axe_.reset();
        }
    } else {
        blocking_axe_.clear();
    }
    if (!selection) {
        blocking_axe_selection_.clear_attack();
        return;
    }
    BlockingAxeSelectionInputs inputs(env, version, client_class_, client, world, player, &world_view_mining_);
    const auto inventory = inputs.inventory();
    if (!inventory) {
        reset_blocking_axe();
        return;
    }
    const auto decision = blocking_axe_selection_.step(*selection, inputs.queries());
    if (decision.slot >= 0) {
        write_blocking_axe_slot(env, *inventory, decision.slot);
    }
}

bool Minecraft::sample_blocking_axe_buckets(JNIEnv* env, GameVersion version, jobject client, jobject player,
                                           const BlockingAxeBucketOptions& options,
                                           ScheduledWindowEvents& window_events) {
    BlockingAxeBucketInputs inputs(env, version, client_class_, client, player, world_entities_, world_view_player_);
    if (!inputs.observe_motion(blocking_axe_buckets_)) {
        blocking_axe_buckets_.reset();
        return false;
    }
    const bool modern = version == GameVersion::modern;
    if (!options.water && !options.lava) {
        blocking_axe_buckets_.step(options, modern, inputs, {});
        return false;
    }
    auto next_buckets = blocking_axe_buckets_;
    auto next_rng = blocking_axe_bucket_rng_;
    std::array<double, 4> draws{};
    for (auto& draw : draws) {
        const double low = static_cast<double>(next_rng());
        const double high = static_cast<double>(next_rng());
        draw = (high * 0x1p32 + low) * 0x1p-64;
    }
    const auto decision = next_buckets.step(options, modern, inputs, draws);
    if (!decision.action_count) {
        blocking_axe_buckets_ = next_buckets;
        return decision.path != BlockingAxeBucket::none;
    }
    const auto& inventory = *inputs.inventory();
    if (decision.select_slot && !write_blocking_axe_slot(env, inventory, *decision.select_slot)) {
        return true;
    }
    std::array<ScheduledWindowEvent, 5> requests{};
    for (std::size_t index = 0; index < decision.action_count; ++index) {
        const auto& action = decision.actions[index];
        requests[index] = {scheduled_clock_millis() + action.delay_millis, action.virtual_key, action.pressed};
    }
    if (!window_events.enqueue(requests.data(), decision.action_count)) {
        if (decision.select_slot) {
            write_blocking_axe_slot(env, inventory, inventory.selected_slot);
        }
        return true;
    }
    blocking_axe_bucket_rng_ = next_rng;
    blocking_axe_buckets_ = next_buckets;
    return true;
}

void Minecraft::sample_mushroom_stew(JNIEnv* env, GameVersion version, const MushroomStewOptions& options,
                                     bool include_axe, bool allowed, ScheduledWindowEvents& windows,
                                     ScheduledBindings& bindings) {
    const LocalFrame locals(env, 32);
    const auto client = locals ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
    const auto world = client ? checked_jni(env, env->GetObjectField(client, world_)) : nullptr;
    const auto player = world ? checked_jni(env, env->GetObjectField(client, player_)) : nullptr;
    const auto tick = player ? gui_tick(env, client) : std::nullopt;
    if (!tick) {
        reset_mushroom_stew();
        return;
    }
    if (*tick == mushroom_stew_tick_.value_or(0)) {
        return;
    }
    mushroom_stew_tick_ = tick;
    if (!allowed || !current_screen_ || !settings_ || !checked_jni(env, env->GetObjectField(client, settings_))) {
        mushroom_stew_.reset();
        return;
    }
    const auto screen = env->GetObjectField(client, current_screen_);
    if (clear_jni_error(env) || screen) {
        mushroom_stew_.reset();
        return;
    }

    MushroomStewInputs inputs(env, version, client_class_, player);
    if (!inputs.inventory_available()) {
        return;
    }
    auto next = mushroom_stew_;
    auto next_rng = mushroom_stew_rng_;
    struct Queries {
        MushroomStewInputs& inputs;
        std::mt19937& random;
        bool include_axe;
    } context{inputs, next_rng, include_axe};
    const auto plan = next.step(options, {
        &context,
        [](void* ctx) { return static_cast<Queries*>(ctx)->inputs.selected_slot(); },
        [](void* ctx) -> std::optional<MushroomStewHealth> {
            const auto health = static_cast<Queries*>(ctx)->inputs.current_health();
            return health ? std::optional{MushroomStewHealth{*health}} : std::nullopt;
        },
        [](void* ctx) -> std::optional<MushroomStewHealth> {
            const auto health = static_cast<Queries*>(ctx)->inputs.maximum_health();
            return health ? std::optional{MushroomStewHealth{*health}} : std::nullopt;
        },
        [](void* ctx) { return static_cast<Queries*>(ctx)->inputs.stew_slot(); },
        [](void* ctx) {
            const auto& self = *static_cast<Queries*>(ctx);
            return self.inputs.restore_weapon_slot(self.include_axe);
        },
        [](void* ctx) {
            auto& random = static_cast<Queries*>(ctx)->random;
            const double low = static_cast<double>(random());
            const double high = static_cast<double>(random());
            return (high * 0x1p32 + low) * 0x1p-64;
        },
    }, true, true);
    if (!plan) {
        mushroom_stew_ = next;
        return;
    }

    const auto now = scheduled_clock_millis();
    std::array<ScheduledWindowEvent, 3> window_requests{
        ScheduledWindowEvent{now + static_cast<uint64_t>(plan->use_down_ms), VK_RBUTTON, true},
        ScheduledWindowEvent{now + static_cast<uint64_t>(plan->use_up_ms), VK_RBUTTON, false},
    };
    std::size_t count = 2;
    if (plan->restore) {
        window_requests[count++] = {now + static_cast<uint64_t>(plan->restore->delay_ms),
                                    0x31 + plan->restore->slot, true};
    }
    if (!windows.reserve_additional(count) || (plan->drop_ms && !bindings.reserve_additional(2)) ||
        (plan->stew_slot != plan->previous_slot && !inputs.select_slot(plan->stew_slot))) {
        return;
    }
    // The two queues have room before the selected slot changes.
    windows.enqueue(window_requests.data(), count);
    if (plan->drop_ms) {
        const auto deadline = now + static_cast<uint64_t>(*plan->drop_ms);
        const auto drop = static_cast<int32_t>(Module39Binding::drop);
        bindings.enqueue({deadline, drop, true});
        bindings.enqueue({deadline, drop, false});
    }
    mushroom_stew_ = next;
    mushroom_stew_rng_ = next_rng;
}

void Minecraft::sample_offhand_totem(JNIEnv* env, const OffhandTotemOptions* options, bool allowed,
                                     ScheduledBindings& bindings) {
    const LocalFrame locals(env, 48);
    const auto client = locals ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
    const auto world = client ? checked_jni(env, env->GetObjectField(client, world_)) : nullptr;
    const auto player = world ? checked_jni(env, env->GetObjectField(client, player_)) : nullptr;
    const auto settings = client && settings_ ? checked_jni(env, env->GetObjectField(client, settings_)) : nullptr;
    // The depth phase consumes the GUI tick before broadcasting to a complete host frame.
    if (options && (!world || !player || !settings)) {
        return;
    }
    const auto screen = client && current_screen_ ? env->GetObjectField(client, current_screen_) : nullptr;
    const bool screen_known = current_screen_ && !clear_jni_error(env);
    OffhandTotemInputs inputs(env, client_class_, client, player, screen);
    const auto now = scheduled_clock_millis();
    const OffhandTotemFrame frame{
        host_selection(), player != nullptr, world != nullptr, settings != nullptr,
        screen_known && allowed && !screen, screen_known && inputs.inventory_screen(), now,
    };
    struct Host {
        OffhandTotemInputs& inputs;
        ScheduledBindings& bindings;
        JNIEnv* env;
        jclass client_type;
        jobject settings;
        std::mt19937& random;

        bool queue_inventory(bool closing) const {
            constexpr auto inventory = static_cast<int32_t>(Module39Binding::inventory);
            constexpr auto forward = static_cast<int32_t>(Module39Binding::forward);
            if (!bindings.reserve_additional(closing ? 3 : 2)) {
                return false;
            }
            bindings.enqueue({scheduled_clock_millis() + 75, inventory, true, closing});
            bindings.enqueue({scheduled_clock_millis() + 125, inventory, false, closing});
            if (closing) {
                const LocalFrame keys_frame(env, 16);
                Module39Keys keys;
                if (keys_frame && keys.bind(env, GameVersion::modern, client_type, settings)) {
                    const auto code = keys.scan_code(Module39Binding::forward);
                    if (code > 0 && GetAsyncKeyState(code) < 0) {
                        bindings.enqueue({scheduled_clock_millis() + 125, forward, true});
                    }
                }
            }
            return true;
        }
    } host{inputs, bindings, env, client_class_, settings, offhand_totem_rng_};
    OffhandTotemQueries queries{};
    queries.context = &host;
    queries.current_health = [](void* ctx) -> std::optional<OffhandTotemHealth> {
        const auto health = static_cast<Host*>(ctx)->inputs.current_health();
        return health ? std::optional{OffhandTotemHealth{*health}} : std::nullopt;
    };
    queries.maximum_health = [](void* ctx) -> std::optional<OffhandTotemHealth> {
        const auto health = static_cast<Host*>(ctx)->inputs.maximum_health();
        return health ? std::optional{OffhandTotemHealth{*health}} : std::nullopt;
    };
    queries.fire_resistance = [](void* ctx) { return static_cast<Host*>(ctx)->inputs.fire_resistance(); };
    queries.regeneration = [](void* ctx) { return static_cast<Host*>(ctx)->inputs.regeneration(); };
    queries.offhand = [](void* ctx) { return static_cast<Host*>(ctx)->inputs.offhand(); };
    queries.offhand_empty = [](void* ctx) { return static_cast<Host*>(ctx)->inputs.offhand_empty(); };
    queries.inventory_has_totem = [](void* ctx) { return static_cast<Host*>(ctx)->inputs.inventory_has_totem(); };
    queries.menu_totem_slot = [](void* ctx) { return static_cast<Host*>(ctx)->inputs.menu_totem_slot(); };
    queries.random_unit = [](void* ctx) {
        auto& random = static_cast<Host*>(ctx)->random;
        const double low = static_cast<double>(random());
        const double high = static_cast<double>(random());
        return (high * 0x1p32 + low) * 0x1p-64;
    };
    queries.open_inventory = [](void* ctx) { return static_cast<Host*>(ctx)->queue_inventory(false); };
    queries.close_inventory = [](void* ctx) { return static_cast<Host*>(ctx)->queue_inventory(true); };
    queries.swap_offhand = [](void* ctx, int32_t slot) {
        return static_cast<Host*>(ctx)->inputs.swap_with_offhand(slot);
    };
    if (options) {
        offhand_totem_.step(*options, frame, queries);
    } else {
        offhand_totem_.deactivate(frame, queries);
    }
}

void Minecraft::sample_input_phase(JNIEnv* env, GameVersion version, Module39Runtime& module, Module39Stage stage,
                                   bool allowed, double elapsed, Module39InputContext input, bool run_stage, bool stopping,
                                   ScheduledWindowEvents* window_events, ScheduledWindowRoute* window_route,
                                   std::optional<int32_t> phase_one_tick) {
    const LocalFrame locals(env, 64);
    const auto client = locals ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
    const auto screen = client && current_screen_ ? env->GetObjectField(client, current_screen_) : nullptr;
    allowed = allowed && current_screen_ && !screen;
    if (clear_jni_error(env)) {
        allowed = false;
    }
    const bool dispatch_windows = stage == Module39Stage::four && window_events &&
        (!window_events->empty() || (window_route && window_route->needs_movement_filter_service()));
    const bool read_live_input_host = client && (dispatch_windows || !run_stage);
    const auto settings = read_live_input_host && settings_ ? checked_jni(env, env->GetObjectField(client, settings_))
                                                            : nullptr;
    const auto world = read_live_input_host && world_ ? checked_jni(env, env->GetObjectField(client, world_)) : nullptr;
    const auto player = world && player_ ? checked_jni(env, env->GetObjectField(client, player_)) : nullptr;
    if (!stopping && stage == Module39Stage::four && (module.has_pending_input() || dispatch_windows) && screen &&
        input.window) {
        const auto lookup = JniClassLookup(env, client_class_);
        const bool legacy = version == GameVersion::legacy;
        const auto inventory = lookup.find(legacy ? "azc" : "fwc");
        const auto container = lookup.find(legacy ? "ayl" : "fvb");
        input.inventory_screen = (inventory && env->IsInstanceOf(screen, inventory)) ||
                                 (container && env->IsInstanceOf(screen, container));
    }
    auto* view = view_override_active() ? &view_override_ : nullptr;
    if (module.needs_service()) {
        module.sample(env, version, client_class_, client, run_stage ? world_view_world_ : world,
                      run_stage ? world_view_player_ : player, run_stage ? world_view_settings_ : settings,
                      world_view_sensitivity_, world_entities_, allowed, stage, phase_one_tick, elapsed, view, stopping,
                      input, run_stage, !dispatch_windows);
    }
    if (!dispatch_windows) {
        return;
    }

    const bool ready = window_route && window_route->available() && client && world && player && settings &&
                       (allowed || input.inventory_screen);
    POINT cursor{};
    if (ready) {
        GetCursorPos(&cursor);
    }
    struct DispatchContext {
        JNIEnv* env;
        GameVersion version;
        jclass client_type;
        jobject player;
        ScheduledWindowRoute* route;
    } dispatch{env, version, client_class_, player, window_route};
    window_events->dispatch({
        &dispatch, ready, allowed, cursor.x, cursor.y,
        [](void*) { return scheduled_clock_millis(); },
        [](void* ctx, ScheduledWindowMessage message) { static_cast<DispatchContext*>(ctx)->route->send(message); },
        [](void* ctx, int32_t slot) {
            const auto& self = *static_cast<DispatchContext*>(ctx);
            const LocalFrame refs(self.env, 12);
            const auto inventory = refs ? read_blocking_axe_bucket_inventory(self.env, self.version,
                                                                              self.client_type, self.player) : std::nullopt;
            return inventory && write_blocking_axe_slot(self.env, *inventory, slot);
        },
        [](void* ctx, int32_t key, bool pressed) {
            const auto& self = *static_cast<DispatchContext*>(ctx);
            const auto message = Module39Keys::window_messages(self.version, key);
            if (message) {
                self.route->send_binding(*message, pressed);
            }
        },
    });
    if (!stopping && module.has_pending_input()) {
        module.sample(env, version, client_class_, client, world, player, settings, world_view_sensitivity_,
                      world_entities_, allowed, stage, phase_one_tick, elapsed, view, false, input, false);
    }
    if (window_route) {
        if (!ready) {
            window_route->release_secondary_association();
        }
        window_route->dispatch_movement_filters(ready);
    }
}

bool Minecraft::capture_warning_projection(JNIEnv* env, FireballWarningMatrix& projection) {
    return player_renderer_.retain(env, world_view_client_) &&
           capture_fireball_warning_projection(env, client_class_, projection);
}

std::optional<int32_t> Minecraft::world_texture_tick(JNIEnv* env, bool* frame_available) {
    const LocalFrame locals(env, 6);
    const auto client = locals ? world_view_client_ : nullptr;
    const auto player = client && player_ ? checked_jni(env, env->GetObjectField(client, player_)) : nullptr;
    const auto world = player && world_ ? checked_jni(env, env->GetObjectField(client, world_)) : nullptr;
    if (frame_available) {
        *frame_available = world && settings_ && checked_jni(env, env->GetObjectField(client, settings_));
    }
    return world ? std::optional(gui_tick(env, client).value_or(0)) : std::nullopt;
}

void Minecraft::advance_world_eye(JNIEnv* env) {
    if (!world_view_player_) {
        world_eye_history_ = {};
        return;
    }
    const auto height = world_view_player_sample_.eye_height([&] {
        return read_entity_eye_height(env, GameVersion::modern, world_view_player_);
    });
    if (height && std::isfinite(*height)) {
        const float old = world_eye_history_.current;
        world_eye_history_ = {old + (*height - old) * 0.5f, old};
    }
}

void Minecraft::clear_host_samples(JNIEnv* env) noexcept {
    world_view_player_sample_.clear_derived(env);
    world_view_player_sample_.clear_angles();
    world_view_camera_.clear_derived(env);
    world_entities_.clear_derived(env);
}

std::optional<float> Minecraft::frame_partial(JNIEnv* env, GameVersion version) const {
    const LocalFrame refs(env);
    if (!refs) {
        return std::nullopt;
    }
    const auto client = checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
    return read_render_partial_tick(env, version, client_class_, client, 1.0f);
}

void Minecraft::clear_world_view(JNIEnv* env) noexcept {
    for (auto* member : {&player_renderer_, &player_render_manager_, &player_render_font_}) {
        if (member->object) {
            env->DeleteGlobalRef(std::exchange(member->object, nullptr));
        }
    }
    world_view_player_sample_.clear_references(env);
    world_view_player_sample_ = world_entities::EntitySample(nullptr);
    world_view_sensitivity_.reset();
    world_view_mining_.reset();
    world_view_interaction_allowed_ = false;
    if (world_view_world_) {
        env->DeleteGlobalRef(std::exchange(world_view_world_, nullptr));
    }
    world_view_camera_.clear_references(env);
    if (world_view_camera_.entity) {
        env->DeleteGlobalRef(world_view_camera_.entity);
    }
    world_view_camera_ = world_entities::EntitySample(nullptr);
    if (world_view_player_) {
        env->DeleteGlobalRef(std::exchange(world_view_player_, nullptr));
    }
    if (world_view_settings_) {
        env->DeleteGlobalRef(std::exchange(world_view_settings_, nullptr));
    }
    world_view_endpoints_.reset();
    world_view_eye_.reset();
}

void Minecraft::rebuild_world_frame(JNIEnv* env, GameVersion version, bool window_allows_input) {
    clear_world_view(env);
    const LocalFrame locals(env, 8);
    if (locals && !world_view_client_) {
        const auto client = checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
        world_view_client_ = client ? checked_jni(env, env->NewGlobalRef(client)) : nullptr;
    }
    const auto retain = [&](jfieldID field) -> jobject {
        const auto value = locals && world_view_client_ && field
            ? checked_jni(env, env->GetObjectField(world_view_client_, field)) : nullptr;
        return value ? checked_jni(env, env->NewGlobalRef(value)) : nullptr;
    };
    world_view_world_ = retain(world_);
    world_view_player_ = retain(player_);
    world_view_player_sample_.entity = world_view_player_;
    world_view_camera_.entity = retain(camera_entity_);
    world_view_settings_ = retain(settings_);
    if (locals && world_view_client_) {
        const auto screen = current_screen_ ? env->GetObjectField(world_view_client_, current_screen_) : nullptr;
        world_view_interaction_allowed_ = !clear_jni_error(env) && !screen && window_allows_input;
    }
    if (world_view_world_) {
        world_entities_.capture(env, version, world_view_world_);
    } else {
        world_entities_.clear(env);
    }
}

const WorldViewEndpoints* Minecraft::world_view_endpoints(JNIEnv* env, GameVersion version) {
    if (!world_view_endpoints_ && world_view_camera_.entity) {
        world_view_endpoints_ = read_world_view_endpoints(env, version, world_view_camera_.entity);
    }
    return world_view_endpoints_ ? &*world_view_endpoints_ : nullptr;
}

std::optional<FireballWarningCamera> Minecraft::world_camera(JNIEnv* env, GameVersion version,
                                                            const FireballWarningMatrix* projection,
                                                            WorldViewHistory* history) {
    const LocalFrame locals(env);
    if (!locals || !world_view_camera_.entity) {
        return std::nullopt;
    }
    const auto client = checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
    const auto* endpoints = client ? world_view_endpoints(env, version) : nullptr;
    auto result = endpoints ? read_fireball_warning_camera(env, version, client_class_, client, world_view_camera_,
                                                            world_view_settings_, projection, *endpoints, world_eye_history_,
                                                            world_view_eye_, history)
                            : std::nullopt;
    if (result && history && version == GameVersion::legacy && view_override_active()) {
        const auto angles = view_override_.display();
        history->yaw_pitch = std::array{angles.yaw, angles.pitch};
    }
    return result;
}

bool Minecraft::refresh_dropped_items(JNIEnv* env, GameVersion version, const DroppedItemConfig& settings,
                                      bool allow_axe, const FireballWarningPosition& origin) {
    const LocalFrame locals(env);
    if (!locals || !world_view_world_ || !world_view_player_) {
        return false;
    }
    const auto age = world_view_player_sample_.counter(world_entities::EntityCounter::age, [&] {
        return world_entities::read_entity_age(env, version, world_view_player_);
    });
    if (!age) {
        return false;
    }
    if (dropped_items_.needs_rebuild(*age)) {
        std::vector<DroppedItemSample> items;
        if (!read_dropped_item_inputs(env, version, client_class_, world_view_world_, allow_axe, items,
                                      &world_entities_, {settings.range, origin}, &settings.categories)) {
            return false;
        }
        dropped_items_.update(*age, host_selection(), origin, items, settings);
    }
    return true;
}

std::vector<DroppedItemLabel> Minecraft::collect_dropped_item_labels(const WorldViewHistory& history) {
    group_dropped_item_labels(dropped_items_.records());
    return layout_dropped_item_labels(dropped_items_.records(), history.current, history.previous);
}

std::optional<AssociatedMarkerInput> Minecraft::associated_marker_input(
    JNIEnv* env, GameVersion version, int32_t id, int32_t mode, const FireballWarningCamera& camera,
    const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster, uint64_t now_ms,
    void (*begin_draw)(), std::optional<std::array<float, 3>> color_override) {
    const LocalFrame locals(env, 40);
    if (!locals || !current_screen_ || !world_view_world_ || !world_view_player_ || !world_view_settings_) {
        return std::nullopt;
    }
    const auto client = checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
    if (!client) {
        return std::nullopt;
    }
    const auto screen = env->GetObjectField(client, current_screen_);
    if (clear_jni_error(env) || screen) {
        return std::nullopt;
    }
    begin_draw();
    auto result = read_associated_marker_input(env, version, client_class_, world_entities_, world_view_player_sample_,
                                               world_view_settings_, id, mode, camera, policy, roster, now_ms,
                                               color_override);
    if (result && mode == 1 && view_override_active()) {
        const auto display = view_override_.display();
        result->box.view_rotation_override = std::array{display.yaw, display.pitch};
    }
    return result;
}

void Minecraft::refresh_trajectory(JNIEnv* env, GameVersion version, const OpenDripJvmTrajectoryV1& settings,
                                   int32_t gui_tick, std::optional<TrajectoryHeldPrediction>& held,
                                   int32_t& published_hit) {
    const LocalFrame locals(env, 96);
    if (!locals || !world_view_world_ || !world_view_player_ || !world_view_settings_) {
        return;
    }

    const auto player_age = world_view_player_sample_.counter(world_entities::EntityCounter::age, [&] {
        return world_entities::read_entity_age(env, version, world_view_player_);
    }).value_or(0);
    if (player_age < trajectory_player_age_) {
        trajectory_cache_.clear();
    }
    trajectory_player_age_ = player_age;
    flying_trajectories_.clear();

    TrajectoryCollision collision;
    const auto bind_collision = [&] {
        return !collision.failed() ||
               collision.bind(env, version, client_class_, world_view_world_, world_view_player_, world_entities_);
    };
    if (settings.show_arrows || settings.show_fireballs || settings.show_throwables) {
        const auto cached_flight = [&](int32_t id) -> TrajectoryFlightPath* {
            const auto entry = trajectory_cache_.find(id);
            if (entry == trajectory_cache_.end()) {
                return nullptr;
            }
            auto& flight = entry->second;
            return !flight.valid || flight.expiry_tick >= gui_tick ? &flight : nullptr;
        };

        std::vector<TrajectoryProjectile> projectiles;
        if (read_trajectory_projectiles(env, version, client_class_, settings.show_arrows,
                                        settings.show_fireballs, settings.show_throwables, projectiles, world_entities_,
                                        [&](int32_t id) { return cached_flight(id) != nullptr; })) {
            flying_trajectories_.reserve(projectiles.size());
            for (const auto& projectile : projectiles) {
                if (auto* flight = cached_flight(projectile.id)) {
                    if (flight->valid) {
                        ++flight->age;
                        flying_trajectories_.push_back(*flight);
                    }
                    continue;
                }
                if (!projectile.eligible && !projectile.cache_ineligible) {
                    continue;
                }

                TrajectoryPath path{};
                if (projectile.eligible) {
                    if (!bind_collision()) {
                        break;
                    }
                    path = trace_trajectory(launch_flying_trajectory(projectile), collision.queries());
                    if (collision.failed()) {
                        break;
                    }
                }

                const float* rgb = settings.throwable_rgb;
                switch (projectile.kind) {
                    case TrajectoryProjectileKind::arrow: rgb = settings.arrow_rgb; break;
                    case TrajectoryProjectileKind::fireball: rgb = settings.fireball_rgb; break;
                    case TrajectoryProjectileKind::throwable: break;
                }
                const auto lifetime = projectile.eligible ? static_cast<uint32_t>(trajectory_step_limit) : 1000u;
                const auto expiry_tick = static_cast<int32_t>(static_cast<uint32_t>(gui_tick) + lifetime);
                const auto inserted = trajectory_cache_.insert_or_assign(projectile.id, TrajectoryFlightPath{
                    std::move(path), {rgb[0], rgb[1], rgb[2]}, expiry_tick, projectile.eligible});
                if (inserted.first->second.valid) {
                    flying_trajectories_.push_back(inserted.first->second);
                }
            }
        }
        // Invalid entries suppress recalculation through this scan, including the tick that expires them.
        for (auto entry = trajectory_cache_.begin(); entry != trajectory_cache_.end();) {
            if (entry->second.expiry_tick < gui_tick) {
                entry = trajectory_cache_.erase(entry);
            } else {
                ++entry;
            }
        }
    }

    held.reset();
    published_hit = -1;
    const auto item = read_trajectory_item(env, version, client_class_, world_view_player_sample_);
    const auto pose = item ? read_trajectory_pose(env, version, world_view_player_sample_) : std::nullopt;
    TrajectoryHeldReplayState replay{};
    const auto launch = pose ? launch_held_trajectory(*item, *pose, version == GameVersion::modern,
                                                      settings.preview_bow, &replay) : std::nullopt;
    const bool bound_collision = launch ? bind_collision() : false;
    if (!launch || !bound_collision) {
        return;
    }
    auto path = trace_trajectory(*launch, collision.queries());
    if (collision.failed()) {
        return;
    }
    if (path.hit && path.hit->entity_position && *path.hit->entity_position != trajectory_missing_hit) {
        published_hit = path.hit->entity_id;
    }
    held = TrajectoryHeldPrediction{std::move(path), replay};
}

std::optional<TrajectoryDrawFrame> Minecraft::replay_trajectory(JNIEnv* env, GameVersion version, float partial,
                                                               TrajectoryHeldPrediction& held) {
    const LocalFrame locals(env, 32);
    if (!locals || !world_view_world_ || !world_view_player_) {
        return std::nullopt;
    }
    const auto pose = read_trajectory_draw_pose(env, version, world_view_player_sample_, partial);
    if (!pose) {
        return std::nullopt;
    }
    struct DrawHost {
        JNIEnv* env;
        GameVersion version;
        jclass client_type;
        jobject world;
        jobject player;
        world_entities::WorldEntityFrame& entities;
    };
    DrawHost host{env, version, client_class_, world_view_world_, world_view_player_, world_entities_};
    const TrajectoryReplayQueries queries{
        &host,
        [](void* context, const TrajectoryPosition& from, const TrajectoryPosition& to) -> std::optional<TrajectoryPosition> {
            const auto& scene = *static_cast<DrawHost*>(context);
            TrajectoryCollision ray;
            return ray.bind_block_ray(scene.env, scene.version, scene.client_type, scene.world, scene.player)
                ? ray.reclip_block(from, to) : std::nullopt;
        },
        [](void* context, int32_t id, float partial_tick) -> std::optional<TrajectoryPosition> {
            const auto& scene = *static_cast<DrawHost*>(context);
            auto* env = scene.env;
            const bool modern = scene.version == GameVersion::modern;
            const JniClassLookup lookup(env, scene.client_type);
            const auto type = lookup.find(world_entities::entity_profile(scene.version).entity_type);
            const auto field = type ? world_entities::get_field(env, type, modern ? "p" : "c", "I") : nullptr;
            auto* entity = field ? scene.entities.find_by_id(env, field, id, world_entities::EntityGroup::living) : nullptr;
            return entity ? read_trajectory_interpolated_position(env, scene.version, type, *entity, partial_tick)
                          : std::nullopt;
        },
    };
    return TrajectoryDrawFrame{replay_held_trajectory(held.path, *pose, partial, held.replay, queries), pose->yaw};
}

void Minecraft::refresh_reach_history(JNIEnv* env, GameVersion version, const OpenDripJvmReachHistoryV1& settings,
                                      const OpenDripJvmHudRadarPolicyV1& radar_policy, const HudRadarRoster* roster,
                                      const HudPlayerExclusions* exclusions, float range, bool require_chase,
                                      ReachHistory& history) {
    const LocalFrame refs(env);
    const auto host = refs ? hud_sample_host(env) : std::nullopt;
    if (!host || !hud_sample_settings(env, *host)) {
        history.clear();
        reach_history_identity_.clear(env);
        return;
    }
    if (!reach_history_identity_.matches(env, *host)) {
        history.reset();
        reach_history_identity_.clear(env);
        if (!reach_history_identity_.capture(env, *host)) {
            return;
        }
    }
    ReachHistoryPoint local;
    std::vector<ReachHistoryCandidate> candidates;
    if (!read_reach_history_sample(env, version, client_class_, host->player, world_entities_, settings,
                                  radar_policy, roster, exclusions, local, candidates)) {
        history.clear();
        return;
    }
    history.sample(local, candidates, range, settings.history_length, settings.reset_when_approaching != 0,
                   require_chase);
}

bool Minecraft::reach_history_models(JNIEnv* env, GameVersion version, const ReachHistory& history,
                                     const FireballWarningPosition& origin, std::vector<FireballWarningMatrix>& models) {
    const LocalFrame refs(env);
    const auto host = refs ? hud_sample_host(env) : std::nullopt;
    if (!host || !reach_history_identity_.matches(env, *host)) {
        return true;
    }
    return read_reach_history_models(env, version, client_class_, host->player,
                                     world_entities_, history, origin, models);
}

void Minecraft::refresh_reach_hit(JNIEnv* env, GameVersion version, const ReachHitPolicy& policy, float range,
                                  const ReachHistory* history, ReachHitState& state) {
    const LocalFrame refs(env);
    const auto host = refs ? hud_sample_host(env) : std::nullopt;
    if (!host || !hud_sample_settings(env, *host)) {
        return;
    }
    update_reach_host_hit(env, version, client_class_, host->client, host->player, world_entities_,
                          policy, range, history, state);
}

void Minecraft::sample_interaction_delays(JNIEnv* env, GameVersion version, const FastBreakSettings* fast_break,
                                          const FastPlaceSettings* fast_place, bool module39_active,
                                          InteractionDelayState& state) {
    const LocalFrame refs(env);
    const int32_t selection = host_selection();
    if (!refs || !world_frame_available()) {
        state.stage1(false, module39_active, selection, fast_break, fast_place, {});
        return;
    }
    InteractionDelayInputs inputs(env, version, client_class_, world_view_client_, world_view_player_, world_view_world_,
                                  &world_view_player_sample_);
    state.stage1(true, module39_active, selection, fast_break, fast_place, inputs.host());
}

void Minecraft::sample_module13(JNIEnv* env, GameVersion version, const Module13Options* options, Module13& state,
                                bool input_allowed, ScheduledWindowRoute& route) {
    const LocalFrame refs(env, 64);
    const auto host = refs && options ? hud_sample_host(env) : std::nullopt;
    const auto client = host ? host->client : (refs && client_class_ && instance_
        ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr);
    const auto settings = client && settings_ ? checked_jni(env, env->GetObjectField(client, settings_)) : nullptr;
    Module13Inputs inputs(env, version, client_class_, host ? host->player : nullptr, host ? host->world : nullptr);
    Module39Keys keys;
    const bool mapped = settings && keys.bind(env, version, client_class_, settings);
    struct Actions {
        Module13Inputs& inputs;
        Module39Keys& keys;
        ScheduledWindowRoute& route;
        GameVersion version;
        int virtual_key;
    } actions{inputs, keys, route, version, mapped ? keys.physical_virtual_key(Module39Binding::sneak) : 0};
    const Module13Host callbacks{
        &actions,
        [](void* context) -> std::optional<bool> {
            const auto key = static_cast<Actions*>(context)->virtual_key;
            return key > 0 ? std::optional(GetAsyncKeyState(key) < 0) : std::nullopt;
        },
        [](void* context, bool pressed) {
            auto& action = *static_cast<Actions*>(context);
            if (action.version == GameVersion::legacy) {
                return action.keys.set_binding(Module39Binding::sneak, pressed);
            }
            const auto key = Module39Keys::window_messages(action.version, action.virtual_key);
            return key && action.route.set_sneak(*key, pressed);
        },
        [](void* context, int32_t slot) {
            return static_cast<Actions*>(context)->keys.binding_down(static_cast<Module39Binding>(slot));
        },
        [](void* context) { return static_cast<Actions*>(context)->inputs.main_hand(); },
        [](void* context) { return static_cast<Actions*>(context)->inputs.offhand_block(); },
        [](void* context, bool needs_speed, Module13Geometry& geometry) {
            return static_cast<Actions*>(context)->inputs.geometry(needs_speed, geometry);
        },
        [](void* context, int32_t x, int32_t y, int32_t z) {
            return static_cast<Actions*>(context)->inputs.block_is_air(x, y, z);
        },
    };
    Module13Frame frame;
    frame.player_available = host.has_value();
    frame.world_available = host.has_value();
    frame.settings_available = settings != nullptr;
    frame.input_available = input_allowed;
    if (input_allowed && client && current_screen_) {
        const auto screen = env->GetObjectField(client, current_screen_);
        frame.input_available = !clear_jni_error(env) && !screen;
    }
    if (options) {
        if (frame.player_available && frame.settings_available && frame.input_available) {
            if (!state.state().auto_sneak) {
                inputs.read_pitch(frame);
            }
            if (options->require_on_ground) {
                inputs.read_on_ground(frame);
            }
        }
        state.phase_one(*options, frame, callbacks);
    } else {
        state.deactivate(frame, callbacks);
        if (route.clear_sneak(!frame.input_available || actions.virtual_key <= 0)) {
            state.window_press_released();
        }
    }
}

void Minecraft::sample_module26(JNIEnv* env, GameVersion version, const Module26Options& options, Module26& state,
                                std::string_view splash_effect_substring, bool input_allowed,
                                ScheduledWindowEvents& events, ScheduledWindowRoute& route) {
    const LocalFrame refs(env, 64);
    const auto host = refs ? hud_sample_host(env) : std::nullopt;
    const auto settings = host ? hud_sample_settings(env, *host) : nullptr;
    Module26Frame frame;
    frame.player_available = host.has_value();
    frame.world_available = host.has_value();
    frame.settings_available = settings != nullptr;
    frame.interactable = host && settings && input_allowed && route.available();
    if (frame.interactable && current_screen_) {
        const auto screen = env->GetObjectField(host->client, current_screen_);
        frame.interactable = !clear_jni_error(env) && !screen;
    }
    frame.version = host_selection();
    frame.now = scheduled_clock_millis();
    // An already selected fishing rod can schedule two complete pulses.
    if (frame.interactable && state.state().action != 0 && !events.reserve_additional(4)) {
        return;
    }

    Module26Inputs inputs(env, version, client_class_, host ? host->player : nullptr, splash_effect_substring);
    struct Actions {
        Module26Inputs& inputs;
        ScheduledWindowEvents& events;
        HWND window;
    } actions{inputs, events, route.window()};
    const Module26Host callbacks{
        &actions,
        [](void* context) { return static_cast<Actions*>(context)->inputs.inventory_available(); },
        [](void* context) { return static_cast<Actions*>(context)->inputs.health(); },
        [](void* context, int32_t action) { return static_cast<Actions*>(context)->inputs.find_slot(action); },
        [](void* context) { return static_cast<Actions*>(context)->inputs.selected_slot(); },
        [](void* context, int32_t slot) { static_cast<Actions*>(context)->inputs.select_slot(slot); },
        [](void* context, bool pressed, uint64_t delay) {
            static_cast<Actions*>(context)->events.enqueue({scheduled_clock_millis() + delay, VK_RBUTTON, pressed});
        },
        [](void* context, int32_t slot, uint64_t delay) {
            static_cast<Actions*>(context)->events.enqueue({scheduled_clock_millis() + delay, '1' + slot, true});
        },
        [](void* context, bool pressed) { return post_right_button(static_cast<Actions*>(context)->window, pressed); },
    };
    state.phase_one(options, frame, callbacks);
}

void Minecraft::sample_module35(JNIEnv* env, GameVersion version, Module35& state, bool input_allowed,
                                bool deactivating, std::optional<bool>* frame_sprinting) {
    if (!input_allowed && !deactivating) {
        return;
    }
    const LocalFrame refs(env, 24);
    const auto client = refs && client_class_ && instance_
        ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
    const auto settings = client && settings_ ? checked_jni(env, env->GetObjectField(client, settings_)) : nullptr;
    if (!settings) {
        return;
    }
    if (deactivating) {
        Module35Inputs inputs(env, version, client_class_, nullptr, settings);
        state.deactivate(inputs.host());
        return;
    }
    if (current_screen_) {
        const auto screen = env->GetObjectField(client, current_screen_);
        if (clear_jni_error(env) || screen) {
            return;
        }
    }
    const auto player = player_ ? checked_jni(env, env->GetObjectField(client, player_)) : nullptr;
    if (player) {
        Module35Inputs inputs(env, version, client_class_, player, settings, frame_sprinting);
        state.phase_one(true, inputs.host());
    }
}

void Minecraft::sample_module38(JNIEnv* env, GameVersion version, Module38Options& options, Module38& state,
                                uint64_t now, std::optional<uint64_t> last_secondary_attack,
                                bool input_allowed, ScheduledWindowRoute& route) {
    const LocalFrame refs(env, 64);
    const auto host = refs ? hud_sample_host(env) : std::nullopt;
    const auto settings = host ? hud_sample_settings(env, *host) : nullptr;
    Module38Frame frame;
    frame.millis = now;
    frame.last_secondary_attack_millis = last_secondary_attack;
    if (host && settings) {
        Module38Inputs inputs(env, version, client_class_, host->world, host->player, settings);
        frame.settings_available = true;
        frame.input_available = input_allowed && route.available() && hud_view(env) == HudView::game;
        struct Actions {
            Module38Inputs& inputs;
            ScheduledWindowRoute& route;
        } actions{inputs, route};
        const Module38Host callbacks{
            &actions,
            [](void* context, bool pressed) {
                auto& action = *static_cast<Actions*>(context);
                if (!pressed) {
                    action.route.release_jump();
                } else if (const auto key = action.inputs.jump_key()) {
                    action.route.press_jump(*key);
                }
            },
            [](void* context, double x, double z) {
                static_cast<Actions*>(context)->inputs.write_horizontal_velocity(x, z);
            },
        };
        state.release_jump(frame, callbacks);
        frame.left_down = GetAsyncKeyState(VK_LBUTTON) < 0;
        const bool alternate_range = options.mode == 0 && (options.away_min > 100.0f || options.away_max > 100.0f);
        auto* entities = options.check_target_hurt || options.require_nearby || alternate_range
            ? &world_entities_ : nullptr;
        if (inputs.read_frame(options, frame, entities)) {
            state.phase_one(options, frame, callbacks);
        }
    } else {
        state.release_jump(frame, {});
    }
    if (!frame.input_available) {
        route.clear_jump();
    }
}

void Minecraft::refresh_fireball_warning(JNIEnv* env, GameVersion version, FireballWarning& warning,
                                          const WorldViewMatrices* matrices, std::optional<float> partial) {
    warning.camera.reset();
    warning.entities.clear();
    warning.has_view = false;
    const LocalFrame locals(env);
    const auto* endpoints = locals && partial ? world_view_endpoints(env, version) : nullptr;
    if (endpoints) {
        warning.camera = read_fireball_warning_draw_camera(env, version, *partial, world_view_camera_.entity,
                                                           matrices, *endpoints, world_eye_history_, world_view_eye_);
    }
    warning.has_view = warning.camera.has_value();
    if (warning.has_view && !world_entities_.empty()) {
        const bool arrows = warning.camera->has_projection && (warning.settings.mode == 0 || warning.settings.mode == 1);
        read_fireball_warning_entities(env, version, client_class_, world_entities_, *warning.camera, arrows, warning.entities);
    }
}

std::optional<FireballWarningCamera> Minecraft::player_arrow_camera(JNIEnv* env, GameVersion version,
                                                                    const WorldViewMatrices& matrices, float partial) {
    const LocalFrame locals(env);
    if (!locals || (version == GameVersion::legacy && !world_view_camera_.entity)) {
        return std::nullopt;
    }
    const auto eye = version == GameVersion::modern
        ? read_world_eye_height(env, world_view_camera_.entity, partial, world_eye_history_, world_view_eye_)
        : std::optional(0.0f);
    return eye ? std::optional(FireballWarningCamera{{}, matrices.model_view, matrices.projection, partial, true, *eye})
               : std::nullopt;
}

PositionTrailCaptureFrame Minecraft::position_trail_frame(JNIEnv* env, GameVersion version, bool allow_axe,
                                                           bool& world_changed) {
    const LocalFrame locals(env, 16);
    const auto client = locals ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
    const auto world = world_view_world_;
    world_changed = position_trail_world_ && (!world || !env->IsSameObject(position_trail_world_, world));
    if (world_changed) {
        clear_world_reference(env, position_trail_world_);
    }
    if (!client || !world || !world_view_player_ || !world_view_settings_ || !current_screen_) {
        return {};
    }
    const auto screen = env->GetObjectField(client, current_screen_);
    if (clear_jni_error(env) || screen) {
        return {};
    }
    if (!position_trail_world_) {
        position_trail_world_ = checked_jni(env, env->NewWeakGlobalRef(world));
        if (!position_trail_world_) {
            return {};
        }
    }
    return position_trail_inputs(env, version, client_class_, world_view_player_sample_, allow_axe);
}

std::optional<bool> Minecraft::has_nearby_trail_player(JNIEnv* env, GameVersion version,
                                                       const PositionTrailPositionReader& position,
                                                       const HudRadarRoster* roster,
                                                       const HudPlayerExclusions* exclusions) {
    return has_position_trail_candidate(env, version, client_class_, world_entities_, world_view_player_,
                                        position, roster, exclusions);
}

std::optional<float> Minecraft::position_trail_height(JNIEnv* env, GameVersion version) const {
    const LocalFrame locals(env, 16);
    if (!locals || !world_view_world_ || !position_trail_world_ ||
        !env->IsSameObject(position_trail_world_, world_view_world_) || !world_view_settings_) {
        return std::nullopt;
    }
    const auto player = world_view_player_;
    const JniClassLookup lookup(env, client_class_);
    const auto entity = player ? lookup.find(world_entities::entity_profile(version).entity_type) : nullptr;
    if (!entity) {
        return std::nullopt;
    }
    const world_entities::BodyHeight body_height(env, lookup, entity, version == GameVersion::legacy);
    return body_height.read_finite(env, player);
}

void Minecraft::clear_player_skeletons() noexcept {
    player_skeletons_.primary.clear();
    player_skeletons_.alternate.clear();
    player_skeletons_.primary_tags.clear();
    player_skeletons_.primary_equipment.clear();
}

bool Minecraft::take_player_gpu_publication() noexcept {
    return std::exchange(player_gpu_publication_pending_, false);
}

bool Minecraft::PlayerRenderObject::retain(JNIEnv* env, jobject client) {
    if (!object && field && client) {
        const auto local = checked_jni(env, env->GetObjectField(client, field));
        if (local) {
            object = checked_jni(env, env->NewGlobalRef(local));
            env->DeleteLocalRef(local);
        }
    }
    return object != nullptr;
}

bool Minecraft::player_render_ready(JNIEnv* env) {
    const bool renderer = player_renderer_.retain(env, world_view_client_);
    const bool manager = player_render_manager_.retain(env, world_view_client_);
    const bool font = player_render_font_.retain(env, world_view_client_);
    return renderer && manager && font;
}

bool Minecraft::bind_player_tag_legacy_font(JNIEnv* env, PlayerTagLegacyFont& font) const {
    return font.bind(env, client_class_, player_render_font_.object);
}

bool Minecraft::refresh_player_skeletons(JNIEnv* env, GameVersion version, const OpenDripJvmHudRadarPolicyV1& policy,
                                         const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions,
                                         const PlayerSkeletonCaptureOptions& options) {
    if (!world_frame_available()) {
        return false;
    }
    player_gpu_publication_pending_ = true;
    const auto view = world_view_camera_.entity;
    if (!view) {
        return false;
    }
    if (!read_player_skeleton_inputs(env, version, client_class_, world_view_world_, world_view_player_sample_,
                                     view, world_view_endpoints_, policy, roster, exclusions, options, player_skeletons_,
                                     world_entities_)) {
        clear_player_skeletons();
        return false;
    }
    ++player_skeleton_revision_;
    if (!player_skeleton_view_ || !env->IsSameObject(player_skeleton_view_, view)) {
        clear_world_reference(env, player_skeleton_view_);
        player_skeleton_view_ = checked_jni(env, env->NewWeakGlobalRef(view));
    }
    return true;
}

void Minecraft::clear_block_highlights() {
    block_highlight_palette_ = {};
    block_highlight_descriptions_.fill(0);
    block_highlight_scan_.clear();
    block_highlight_mesh_ = {};
    block_highlight_effects_ = false;
}

void Minecraft::refresh_block_highlights(JNIEnv* env, GameVersion version, const BlockHighlightPaletteConfig& config) {
    const LocalFrame locals(env, 48);
    const auto host = locals ? hud_sample_host(env) : std::nullopt;
    if (!host || !hud_sample_settings(env, *host)) {
        return;
    }
    const auto update = block_highlight_palette_.tick(config);
    block_highlight_scan_.configuration_changed(update.restart_scan, update.invalidate_count);
    const auto& profile = world_entities::entity_profile(version);
    const JniClassLookup lookup(env, client_class_);
    const auto entity = lookup.find(profile.entity_type);
    world_entities::Coordinates coordinates;
    std::array<double, 3> position{};
    BlockHighlightWorldReader bridge;
    if (!coordinates.bind(env, lookup, entity, profile) || !coordinates.current(env, host->player, position) ||
        !bridge.bind(env, version, client_class_, host->world, block_highlight_palette_, config.mode,
                     block_highlight_descriptions_)) {
        return;
    }
    const auto minimum_y = bridge.minimum_y();
    if (minimum_y) {
        const auto selection = host_selection();
        const BlockHighlightScanSettings settings{selection, config.span, config.mode, config.validation != 0};
        try {
            block_highlight_scan_.tick(position, *minimum_y, settings, bridge.world());
        } catch (...) {
            clear_block_highlights();
            throw;
        }
    }
}

const BlockHighlightMesh* Minecraft::block_highlight_mesh(JNIEnv* env, std::int32_t version_selection,
                                                          const BlockHighlightPaletteConfig& config, bool effects) {
    const auto& records = block_highlight_scan_.records();
    if (records.empty()) {
        return nullptr;
    }
    const LocalFrame locals(env, 2);
    const auto client = locals && player_ ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
    if (!client || !checked_jni(env, env->GetObjectField(client, player_))) {
        return nullptr;
    }
    if (block_highlight_scan_.take_dirty() || block_highlight_effects_ != effects) {
        const BlockHighlightMeshSettings settings{
            version_selection, config.mode, config.validation != 0, block_highlight_scan_.validation_mode(), effects
        };
        block_highlight_effects_.reset();
        block_highlight_mesh_ = build_block_highlight_mesh(records, block_highlight_palette_.materials(), settings);
        block_highlight_effects_ = effects;
        ++block_highlight_mesh_revision_;
    }
    return &block_highlight_mesh_;
}

void Minecraft::refresh_bed_labels(JNIEnv* env, GameVersion version, BedLabels* labels) {
    if (!labels || !world_view_world_ || !world_view_player_ || !world_view_settings_) {
        return;
    }
    const LocalFrame locals(env, 48);
    if (!locals) {
        return;
    }
    const auto player_age = world_view_player_sample_.counter(world_entities::EntityCounter::age, [&] {
        return world_entities::read_entity_age(env, version, world_view_player_);
    });
    const auto& profile = world_entities::entity_profile(version);
    const JniClassLookup lookup(env, client_class_);
    const auto entity = lookup.find(profile.entity_type);
    world_entities::Coordinates coordinates;
    BedLabelWorldReader bridge(world_view_player_sample_, coordinates);
    if (!player_age || !entity || !coordinates.bind_current(env, lookup, entity, profile) ||
        !bridge.bind(env, version, client_class_, world_view_world_, bed_label_palette_)) {
        labels->invalidate_frame();
        return;
    }
    labels->tick(*player_age, bridge.world());
}

std::optional<BedLabelView> Minecraft::bed_label_view(JNIEnv* env, GameVersion version,
                                                    const WorldViewMatrices& matrices, float partial) {
    if (!world_view_player_ || !std::isfinite(partial)) {
        return std::nullopt;
    }
    const LocalFrame locals(env);
    if (!locals) {
        return std::nullopt;
    }
    const auto& profile = world_entities::entity_profile(version);
    const JniClassLookup lookup(env, client_class_);
    const auto entity = lookup.find(profile.entity_type);
    world_entities::Coordinates coordinates;
    std::array<double, 3> position;
    if (!entity || !coordinates.bind(env, lookup, entity, profile) ||
        !world_view_player_sample_.interpolated(env, coordinates, partial, position)) {
        return std::nullopt;
    }
    const auto eye_offset = version == GameVersion::modern
        ? read_world_eye_height(env, world_view_camera_.entity, partial, world_eye_history_, world_view_eye_)
        : std::optional(0.0f);
    return eye_offset
        ? std::optional(BedLabelView{position, matrices.model_view, matrices.projection, *eye_offset, 0, 0})
        : std::nullopt;
}

void Minecraft::sample_module28(JNIEnv* env, GameVersion version, const Module28Options& options, Module28& state,
                                const Module28Buttons& buttons) {
    if (!world_frame_available() || !world_view_interaction_allowed_) {
        state.stop(buttons);
        return;
    }
    const LocalFrame refs(env, 16);
    if (!refs) {
        state.stop(buttons);
        return;
    }
    Module28Inputs inputs(env, version, client_class_, world_view_client_, world_view_player_,
                          &world_view_player_sample_, &world_view_mining_);
    state.phase_one(host_selection(), true, options, inputs.host(buttons));
}

void Minecraft::release(JNIEnv* env) {
    world_entities_.clear(env);
    reach_history_identity_.clear(env);
    clear_world_view(env);
    player_renderer_ = player_render_manager_ = player_render_font_ = {};
    if (world_view_client_) {
        env->DeleteGlobalRef(std::exchange(world_view_client_, nullptr));
    }
    clear_world_reference(env, blocking_axe_world_);
    clear_block_highlights();
    clear_world_reference(env, player_skeleton_view_);
    clear_player_skeletons();
    clear_world_reference(env, position_trail_world_);
    flying_trajectories_.clear();
    trajectory_cache_.clear();
    trajectory_player_age_ = 0;
    env->DeleteGlobalRef(client_class_);
    env->DeleteGlobalRef(double_class_);
    env->DeleteGlobalRef(framebuffer_helper_);
    env->DeleteGlobalRef(chat_class_);
    env->DeleteGlobalRef(std::exchange(legacy_clear_color_, nullptr));
    legacy_clear_color_fields_ = {};
    env->DeleteGlobalRef(world_cull_.state);
    env->DeleteGlobalRef(world_depth_.state);
    env->DeleteGlobalRef(world_blend_.state);
    env->DeleteGlobalRef(world_lighting_.state);
    env->DeleteGlobalRef(world_alpha_.state);
    for (const auto record : world_texture_.records) {
        env->DeleteGlobalRef(record);
    }
    env->DeleteGlobalRef(world_texture_.manager);
    world_cull_ = {};
    world_depth_ = {};
    world_blend_ = {};
    world_lighting_ = {};
    world_alpha_ = {};
    world_texture_ = {};
    view_override_inputs_ = {};
    view_override_world_pass_ = nullptr;
    view_override_orient_ = nullptr;
    client_class_ = double_class_ = framebuffer_helper_ = chat_class_ = nullptr;
    render_target_ = color_texture_ = nullptr;
    main_render_target_ = framebuffer_id_ = nullptr;
    framebuffer_enabled_ = nullptr;
    current_screen_ = camera_entity_ = nullptr;
    gui_ = gui_tick_ = nullptr;
    gui_tick_name_ = nullptr;
    instance_ = settings_ = player_ = world_ = nullptr;
    gamma_ = option_value_ = double_value_ = nullptr;
    direct_double_gamma_ = shared_host_layout_ = requested_host_layout_ = false;
    legacy_ = true;
    set_host_mapping(HostMapping::legacy_notch);
    display_window_ = display_width_ = display_height_ = nullptr;
    chat_class_name_ = nullptr;
}

std::optional<jobject> Minecraft::boxed_gamma(JNIEnv* env, jobject settings) const {
    const auto option = env->GetObjectField(settings, gamma_);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!option) {
        return option;
    }
    const auto value = env->GetObjectField(option, option_value_);
    const bool failed = clear_jni_error(env);
    env->DeleteLocalRef(option);
    if (failed) {
        return std::nullopt;
    }
    if (value && !env->IsInstanceOf(value, double_class_)) {
        env->DeleteLocalRef(value);
        return std::nullopt;
    }
    return value;
}

struct Minecraft::GammaHost {
    JNIEnv* env;
    const Minecraft& game;
    jobject settings;

    OpenDripHostV1 access() {
        return {sizeof(OpenDripHostV1), this, read, write};
    }

    static int read(void* context, float* value) {
        const auto& host = *static_cast<const GammaHost*>(context);
        const auto& game = host.game;
        auto* env = host.env;
        if (game.option_value_) {
            const auto boxed = game.boxed_gamma(env, host.settings);
            if (!boxed) {
                return 0;
            }
            *value = *boxed ? static_cast<float>(env->GetDoubleField(*boxed, game.double_value_)) : 0.0f;
            if (*boxed) {
                env->DeleteLocalRef(*boxed);
            }
        } else if (game.direct_double_gamma_) {
            *value = static_cast<float>(env->GetDoubleField(host.settings, game.gamma_));
        } else {
            *value = env->GetFloatField(host.settings, game.gamma_);
        }
        return !clear_jni_error(env);
    }

    static int write(void* context, float value) {
        const auto& host = *static_cast<const GammaHost*>(context);
        const auto& game = host.game;
        auto* env = host.env;
        if (game.option_value_) {
            const auto boxed = game.boxed_gamma(env, host.settings);
            if (!boxed) {
                return 0;
            }
            if (*boxed) {
                env->SetDoubleField(*boxed, game.double_value_, static_cast<double>(value));
                env->DeleteLocalRef(*boxed);
            }
        } else if (game.direct_double_gamma_) {
            env->SetDoubleField(host.settings, game.gamma_, static_cast<double>(value));
        } else {
            env->SetFloatField(host.settings, game.gamma_, value);
        }
        return !clear_jni_error(env);
    }
};

void Minecraft::advance_brightness(JNIEnv* env, bool enabled, double elapsed_seconds) {
    if (!world_frame_available()) {
        return;
    }
    const auto thread = std::this_thread::get_id();
    if (brightness_thread_ == std::thread::id{} && enabled) {
        brightness_thread_ = thread;
    }
    if (brightness_thread_ == thread) {
        GammaHost host{env, *this, world_view_settings_};
        brightness_.frame(host.access(), enabled, elapsed_seconds);
    }
}

bool Minecraft::stop(JNIEnv* env) {
    if (brightness_thread_ != std::thread::id{} && brightness_thread_ != std::this_thread::get_id()) {
        return false;
    }
    if (world_view_settings_) {
        GammaHost host{env, *this, world_view_settings_};
        if (!brightness_.stop(host.access())) {
            return false;
        }
    }
    brightness_ = {};
    brightness_thread_ = {};
    return true;
}

}
