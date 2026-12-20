#include "jvm/scheduled_window_route.hpp"
#include "modules/shared/scheduled_window_events.hpp"
#include "modules/combat/triggerbot.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace opendrip;

constexpr uint32_t seed = 12345;
constexpr int32_t target_id = 42;
constexpr SecondaryAssociationSelection in_range{target_id, false};
constexpr SecondaryAssociationSelection extended_range{target_id, true};
constexpr auto secondary = WindowEventOwner::secondary_association;
constexpr auto shared = WindowEventOwner::shared;

void require(bool accepted, const char* message) {
    if (!accepted) {
        throw std::runtime_error(message);
    }
}

bool ready(SecondaryAssociation& association, const SecondaryAssociationPolicy& policy, float cooldown) {
    SecondaryAssociationReadiness inputs;
    inputs.interaction = true;
    inputs.grounded = true;
    inputs.cooldown = cooldown;
    return association.ready(policy, inputs);
}

void check_threshold(SecondaryAssociation& association, const SecondaryAssociationPolicy& policy, float threshold) {
    require(!ready(association, policy, threshold), "completion restarts the phase-one warmup");
    require(!ready(association, policy, std::nextafter(threshold, 0.f)), "cooldown just below the threshold");
    require(association.published_id() == target_id, "timing deferrals retain the published ID");
    require(ready(association, policy, threshold), "cooldown equal to the threshold");
}

void check_cooldown_and_delay(bool fixed, float threshold, uint64_t first_delay, uint64_t second_delay) {
    SecondaryAssociation association;
    association.seed(seed);
    SecondaryAssociationPolicy policy;
    policy.minimum_cooldown_percent = 75.f;
    policy.use_fixed_legacy_cooldown = fixed;

    require(!ready(association, policy, 1.f), "initial phase-one warmup");
    require(ready(association, policy, 1.f), "initial cooldown threshold is zero");
    require(association.publish(policy, in_range, -1, -1), "initial successful publication");
    require(association.finish_publication() == first_delay, "first post-publication random delay");
    check_threshold(association, policy, threshold);

    require(!association.publish(policy, in_range, target_id + 1, -1), "higher priority rejects the candidate");
    require(association.published_id() == -1, "priority rejection clears the published ID");
    require(association.publish(policy, in_range, -1, -1), "publication after a priority conflict");
    require(association.finish_publication() == second_delay, "priority rejection preserves the RNG position");
}

void check_range_gate() {
    SecondaryAssociation association;
    association.seed(seed);
    SecondaryAssociationPolicy policy;
    policy.minimum_cooldown_percent = 75.f;
    policy.selection.range_extension = 89;
    require(association.publish(policy, extended_range, -1, -1), "first range roll of 89 allows an exact match");
    require(association.finish_publication() == 134, "successful range roll draws a multiplier before cooldown and delay");
    check_threshold(association, policy, 0x1.20babep-2f);

    association = SecondaryAssociation{};
    association.seed(seed);
    policy.use_fixed_legacy_cooldown = true;
    policy.selection.range_extension = 88;
    require(!association.publish(policy, extended_range, -1, -1), "one below the first range roll rejects the candidate");
    require(association.published_id() == -1, "range rejection clears the published ID");
    require(association.publish(policy, in_range, -1, -1), "base range publication after an extended range rejection");
    require(association.finish_publication() == 71, "failed range roll consumes only its range sample");
}

struct WindowTrace {
    uint64_t millis = 0;
    std::vector<ScheduledWindowMessage> messages;

    void dispatch(ScheduledWindowEvents& queue, int32_t x, int32_t y) {
        queue.dispatch({this, true, true, x, y,
                        [](void* context) { return static_cast<WindowTrace*>(context)->millis; },
                        [](void* context, ScheduledWindowMessage message) {
                            static_cast<WindowTrace*>(context)->messages.push_back(message);
                        },
                        nullptr});
    }
};

bool matches(ScheduledWindowMessage message, uint32_t id, uint32_t buttons, uint32_t cursor, WindowEventOwner owner) {
    return message.id == id && message.wparam == buttons && message.lparam == cursor && message.owner == owner;
}

void check_window_queue() {
    ScheduledWindowEvents queue;
    WindowTrace trace;
    require(queue.enqueue({100, 1, true}), "queue shared left press");
    require(queue.enqueue({100, 1, false, 1, secondary}), "queue owned release at the same deadline");
    require(queue.enqueue({100, 1, true}), "queue a second shared left press at the same deadline");
    require(queue.enqueue({200, 1, false, 1, secondary}), "queue a later owned release");
    require(queue.enqueue({200, 1, false}), "queue a later shared left release with the same source number");
    require(queue.enqueue({201, 1, false, 1, secondary}), "queue another owned release before cancellation");
    require(queue.enqueue({201, 2, true}), "queue a later shared right press");

    trace.millis = 99;
    trace.dispatch(queue, 32, 48);
    require(trace.messages.empty() && !queue.empty(), "pending events do not use the earlier cursor");
    trace.millis = 100;
    trace.dispatch(queue, -3, -10);
    constexpr uint32_t first_cursor = 0xfff6fffdu;
    require(trace.messages.size() == 3 && !queue.empty(), "all and only same-deadline events dispatch");
    require(matches(trace.messages[0], 0x201, 1, first_cursor, shared) &&
            matches(trace.messages[1], 0x202, 1, first_cursor, secondary) &&
            matches(trace.messages[2], 0x201, 1, first_cursor, shared), "left press, release and press retain order and owner");

    queue.cancel(secondary);
    trace.messages.clear();
    trace.millis = 200;
    trace.dispatch(queue, 7, 5);
    require(trace.messages.size() == 1 && matches(trace.messages[0], 0x202, 1, 0x00050007, shared),
            "cancel preserves the shared release for the same key, deadline, and source number");
    trace.messages.clear();
    trace.millis = 201;
    trace.dispatch(queue, 9, 6);
    require(trace.messages.size() == 1 && matches(trace.messages[0], 0x204, 2, 0x00060009, shared) && queue.empty(),
            "cancel removes every owned release and preserves later shared input");
}

struct MouseMessage {
    UINT id;
    WPARAM buttons;
    LPARAM cursor;
};

class MessageWindow {
public:
    MessageWindow() : handle(CreateWindowExA(0, "STATIC", "", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr)) {
        if (handle) {
            SetWindowLongPtrA(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
            previous_ = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(handle, GWLP_WNDPROC,
                                                                    reinterpret_cast<LONG_PTR>(receive)));
        }
    }

    ~MessageWindow() {
        if (handle) {
            DestroyWindow(handle);
        }
    }

    MessageWindow(const MessageWindow&) = delete;
    MessageWindow& operator=(const MessageWindow&) = delete;

    const HWND handle;
    std::array<MouseMessage, 16> messages{};
    std::size_t count = 0;

private:
    static LRESULT CALLBACK receive(HWND window, UINT id, WPARAM buttons, LPARAM cursor) noexcept {
        auto* self = reinterpret_cast<MessageWindow*>(GetWindowLongPtrA(window, GWLP_USERDATA));
        if (!self) {
            return DefWindowProcA(window, id, buttons, cursor);
        }
        if (id == WM_LBUTTONDOWN || id == WM_LBUTTONUP) {
            if (self->count < self->messages.size()) {
                self->messages[self->count] = {id, buttons, cursor};
            }
            ++self->count;
            return 0;
        }
        return CallWindowProcA(self->previous_, window, id, buttons, cursor);
    }

    WNDPROC previous_ = nullptr;
};

void check_window_route() {
    MessageWindow first;
    MessageWindow second;
    require(first.handle && second.handle, "create same-thread message-only windows");
    ScheduledWindowRoute route;
    route.capture(first.handle);
    require(route.available(), "capture the first window's original procedure");

    route.press_secondary_association();
    require(first.count == 1, "press calls the captured procedure synchronously");
    const auto& press = first.messages[0];
    require(press.id == WM_LBUTTONDOWN && press.buttons == VK_LBUTTON, "immediate press message and wParam");
    const auto cursor_bits = static_cast<uint32_t>(press.cursor);
    require(press.cursor == static_cast<LPARAM>(static_cast<int32_t>(cursor_bits)), "press sign-extends its cursor bits");

    ScheduledWindowEvents queue;
    require(queue.enqueue({100, VK_LBUTTON, false, 1, secondary}), "queue owned release for test window");
    queue.dispatch({&route, true, true, -3, -10, [](void*) -> uint64_t { return 100; },
                    [](void* context, ScheduledWindowMessage message) {
                        static_cast<ScheduledWindowRoute*>(context)->send(message);
                    },
                    nullptr});
    require(first.count == 2 && queue.empty(), "expiry sends one release to the captured procedure");
    const auto& release = first.messages[1];
    require(release.id == WM_LBUTTONUP && release.buttons == VK_LBUTTON &&
            release.cursor == static_cast<LPARAM>(0xfff6fffdu), "queued release zero-extends the current negative cursor");
    route.capture(nullptr);
    require(first.count == 2, "shutdown after a queued release sends no duplicate");

    route.capture(first.handle);
    route.press_secondary_association();
    route.release_secondary_association();
    route.release_secondary_association();
    require(first.count == 4 && first.messages[3].id == WM_LBUTTONUP && first.messages[3].buttons == VK_LBUTTON,
            "manual lifecycle release sends exactly one release");

    route.press_secondary_association();
    route.capture(second.handle);
    require(route.available() && first.count == 6 && first.messages[5].id == WM_LBUTTONUP && second.count == 0,
            "capturing a different window releases the old window before switching");
    route.press_secondary_association();
    route.capture(nullptr);
    require(first.count == 6 && second.count == 2 && second.messages[0].id == WM_LBUTTONDOWN &&
            second.messages[1].id == WM_LBUTTONUP, "closing the route releases the newly captured window once");
}

} // namespace

int main() {
    try {
        // The captured distribution combines pairs of MT19937 words with the first word in the low half.
        check_cooldown_and_delay(true, 0.75f, 140, 71);
        check_cooldown_and_delay(false, 0x1.79ac44p-1f, 71, 134);
        check_range_gate();
        check_window_queue();
        check_window_route();
    } catch (const std::runtime_error& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
