#include "options_brightness.hpp"

namespace opendrip {

namespace {

constexpr float unset = -1.0f;
constexpr float target = 15.0f;

}

bool Brightness::frame(const OpenDripHostV1& host, bool enabled, double elapsed_seconds) {
    if (enabled) {
        if (original_ == unset) {
            float value;
            if (!host.read_gamma(host.host, &value)) {
                return false;
            }
            original_ = current_ = value;
        }
        if (current_ != unset && current_ < target) {
            const float next = current_ + static_cast<float>(elapsed_seconds * 10.0);
            if (!host.write_gamma(host.host, next)) {
                return false;
            }
            current_ = next;
            return true;
        }

        float value;
        if (!host.read_gamma(host.host, &value)) {
            return false;
        }
        return !(value < target) || host.write_gamma(host.host, target);
    }

    if (current_ == unset) {
        return restore(host);
    }
    const float next = current_ + static_cast<float>(elapsed_seconds * -10.0);
    // Unordered comparison follows the same write path as a descending value
    // still above the saved brightness.
    if (original_ >= next) {
        if (original_ == unset) {
            current_ = next;
            return true;
        }
        return restore(host);
    }
    if (!host.write_gamma(host.host, next)) {
        return false;
    }
    current_ = next;
    return true;
}

bool Brightness::stop(const OpenDripHostV1& host) {
    return restore(host);
}

bool Brightness::restore(const OpenDripHostV1& host) {
    if (original_ == unset) {
        return true;
    }
    if (!host.write_gamma(host.host, original_)) {
        return false;
    }
    original_ = current_ = unset;
    return true;
}

}
