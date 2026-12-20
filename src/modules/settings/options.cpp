#include "options.hpp"

namespace opendrip {

void Module28::phase_one(int version, bool interactable, const Module28Options& options, const Module28Host& host) {
    if (!interactable) {
        stop(host.buttons);
        return;
    }
    if (options.clear_jump_delay) {
        host.clear_jump_delay(host.context);
    }
    if (options.resume_food_use) {
        resume_food_use(host);
    }
    if (version < 14) {
        return;
    }
    if (options.clear_miss_time) {
        host.clear_miss_time(host.context);
    }
    if (host.buttons.physical_right_down(host.buttons.context)) {
        host.cancel_block_break(host.context);
    }
}

void Module28::stop(const Module28Buttons& buttons) {
    tracked_slot_ = -1;
    if (right_latched_) {
        buttons.post_right(buttons.context, false);
        right_latched_ = false;
    }
}

void Module28::resume_food_use(const Module28Host& host) {
    const auto selected = host.read_selected_food(host.context);
    const auto& buttons = host.buttons;
    if (!selected) {
        tracked_slot_ = -1;
        return;
    }
    if (selected->food && selected->remaining_use_ticks != 0) {
        if (selected->remaining_use_ticks == 1) {
            if (buttons.post_right(buttons.context, false)) {
                right_latched_ = false;
            }
            tracked_slot_ = selected->slot;
        }
        return;
    }
    if (tracked_slot_ != -1 && tracked_slot_ != selected->slot) {
        if (buttons.physical_right_down(buttons.context) && !right_latched_ && buttons.post_right(buttons.context, true)) {
            right_latched_ = true;
        }
        tracked_slot_ = -1;
    }
}

}
