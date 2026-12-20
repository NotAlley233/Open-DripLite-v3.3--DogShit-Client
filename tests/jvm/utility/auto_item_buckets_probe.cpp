#include "jvm/utility/auto_item_bucket_inputs.hpp"
#include "jvm/jni_objects.hpp"
#include "jvm/minecraft.hpp"
#include "jvm/scheduled_window_route.hpp"
#include "jvm/world_entities.hpp"
#include "modules/shared/scheduled_window_events.hpp"

namespace opendrip {

bool clear_jni_error(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

namespace {

struct PlayerFrame {
    JNIEnv* env;
    world_entities::WorldEntityFrame players{};

    ~PlayerFrame() { players.clear(env); }
};

struct Delivery {
    JNIEnv* env;
    const BlockingAxeInput& inventory;
    uint64_t now = 1000;
    ScheduledWindowRoute route;
    std::array<ScheduledWindowMessage, 4> mouse{};
    std::size_t mouse_count = 0;
    std::optional<int32_t> restored;
};

LRESULT CALLBACK record_mouse(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* state = reinterpret_cast<Delivery*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (state && (message == WM_RBUTTONDOWN || message == WM_RBUTTONUP)) {
        if (state->mouse_count < state->mouse.size()) {
            state->mouse[state->mouse_count] = {message, static_cast<uint32_t>(wparam), static_cast<uint32_t>(lparam)};
        }
        ++state->mouse_count;
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

class MessageWindow {
public:
    MessageWindow() = default;
    ~MessageWindow() {
        if (window_) {
            DestroyWindow(window_);
        }
    }
    MessageWindow(const MessageWindow&) = delete;
    MessageWindow& operator=(const MessageWindow&) = delete;

    bool capture(Delivery& delivery) {
        window_ = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                  nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!window_) {
            return false;
        }
        SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&delivery));
        if (!SetWindowLongPtrW(window_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(record_mouse))) {
            return false;
        }
        delivery.route.capture(window_);
        return delivery.route.available() &&
               SetWindowLongPtrW(window_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(DefWindowProcW));
    }

private:
    HWND window_ = nullptr;
};

}

}

extern "C" JNIEXPORT jint JNICALL Java_AutoItemBucketsFixture_probe(
    JNIEnv* env, jclass, jboolean modern, jboolean lava, jboolean falling, jclass client_type, jobject client, jobject world,
    jobject player) {
    opendrip::set_host_mapping(modern == JNI_TRUE ? opendrip::HostMapping::modern_notch : opendrip::HostMapping::legacy_notch);
    using namespace opendrip;
    const LocalFrame refs(env, 100);
    const auto version = modern ? GameVersion::modern : GameVersion::legacy;
    const BlockingAxeBucketOptions options{true, true, 11.0f};
    PlayerFrame frame{env};
    if (!refs || !frame.players.capture(env, version, world)) {
        return 1;
    }

    BlockingAxeBuckets buckets;
    if (falling) {
        buckets.observe_motion(true, 67.0);
    }
    BlockingAxeBucketInputs inputs(env, version, client_type, client, player, frame.players, player);
    if (!inputs.observe_motion(buckets) || buckets.fall_distance() != (falling ? 3.0 : 0.0)) {
        return 2;
    }
    constexpr std::array draws{0.5, 0.5, 0.5, 0.5};
    const auto decision = buckets.step(options, modern != JNI_FALSE, inputs, draws);
    const auto& source_inventory = inputs.inventory();
    if (!source_inventory || source_inventory->selected_slot != 7) {
        return 3;
    }
    if (decision.path != (lava ? BlockingAxeBucket::lava : BlockingAxeBucket::water) ||
        decision.action_count != (lava ? 4u : 5u) ||
        (lava ? decision.select_slot.has_value() || buckets.last_lava_tick() != 42
              : decision.select_slot != 5 || buckets.last_water_tick() != 42)) {
        return 5;
    }
    if (decision.select_slot && !write_blocking_axe_slot(env, *source_inventory, *decision.select_slot)) {
        return 6;
    }
    const auto inventory = read_blocking_axe_bucket_inventory(env, version, client_type, player);
    if (!inventory || inventory->selected_slot != (lava ? 7 : 5)) {
        return 7;
    }
    BlockingAxeBucketInputs next_inputs(env, version, client_type, client, player, frame.players, player);
    if (!next_inputs.observe_motion(buckets)) {
        return 4;
    }
    const auto cooldown = buckets.step(options, modern != JNI_FALSE, next_inputs, draws);
    if (cooldown.path != decision.path || cooldown.action_count || cooldown.select_slot) {
        return 8;
    }

    ScheduledWindowEvents events;
    Delivery delivery{env, *inventory, 1000, {}, {}, 0, {}};
    MessageWindow window;
    if (!window.capture(delivery)) {
        return 9;
    }
    for (std::size_t index = 0; index < decision.action_count; ++index) {
        const auto& action = decision.actions[index];
        if (!events.enqueue({delivery.now + action.delay_millis, action.virtual_key, action.pressed})) {
            return 10;
        }
    }
    const ScheduledWindowEventHost output{
        &delivery, true, true, -27, 123,
        [](void* context) { return static_cast<Delivery*>(context)->now; },
        [](void* context, ScheduledWindowMessage message) { static_cast<Delivery*>(context)->route.send(message); },
        [](void* context, int32_t slot) {
            auto& state = *static_cast<Delivery*>(context);
            state.restored = slot;
            return write_blocking_axe_slot(state.env, state.inventory, slot);
        },
    };
    events.dispatch(output);
    if (delivery.mouse_count != (lava ? 1u : 0u) || delivery.restored) {
        return 11;
    }
    delivery.now += 1000;
    events.dispatch(output);
    if ((!lava && delivery.restored != 7) || (lava && delivery.restored) ||
        delivery.mouse_count != delivery.mouse.size() || !events.empty() || env->ExceptionCheck()) {
        return 12;
    }
    for (std::size_t index = 0; index < delivery.mouse.size(); ++index) {
        const auto& event = delivery.mouse[index];
        if (event.id != 0x204 + index % 2 || event.wparam != 2 || event.lparam != 0x007bffe5) {
            return 13;
        }
    }
    return 0;
}
