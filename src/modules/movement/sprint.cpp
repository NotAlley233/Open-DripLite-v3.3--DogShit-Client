#include "sprint.hpp"

namespace opendrip {

void Module35::phase_one(bool interactable, const Module35Host& host) {
    if (!interactable) {
        return;
    }
    if (blocked_ticks_ > 0) {
        --blocked_ticks_;
        return;
    }
    blocked_ticks_ = 0;
    if (host.set_binding) {
        host.set_binding(host.context, true);
    }
    if (host.sprinting && host.sprinting(host.context) && host.set_sprinting) {
        host.set_sprinting(host.context, true);
    }
}

void Module35::deactivate(const Module35Host& host) const {
    if (host.set_binding) {
        host.set_binding(host.context, false);
    }
}

void Module35::pause_for_secondary_attack(const Module35Host& host) {
    pause_next_phase();
    if (host.set_binding) {
        host.set_binding(host.context, false);
    }
    if (host.set_sprinting) {
        host.set_sprinting(host.context, false);
    }
}

}
