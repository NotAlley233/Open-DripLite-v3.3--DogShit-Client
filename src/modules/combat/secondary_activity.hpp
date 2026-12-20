#pragma once

#include <cstdint>

namespace opendrip {

// The four consumers compare the frame clock against the last triggerbot
// activity with an unsigned millisecond difference of at most 200.
class SecondaryActivity {
public:
    static constexpr uint64_t window_millis = 200;

    void publish(uint64_t millis) noexcept { published_millis_ = millis; }
    void clear() noexcept { published_millis_ = 0; }
    uint64_t published() const noexcept { return published_millis_; }

    bool active(uint64_t now) const noexcept {
        return published_millis_ != 0 && now - published_millis_ <= window_millis;
    }

private:
    uint64_t published_millis_ = 0;
};

}
