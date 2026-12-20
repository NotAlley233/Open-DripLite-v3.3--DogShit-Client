#include "auto_item_hold.hpp"

#include <array>
#include <cstring>
#include <iostream>
#include <string>

using namespace opendrip;

namespace {

struct Frame {
    bool eligible = false;
    BlockingAxeHoldAges ages{};
    std::optional<BlockingAxeHoldAim> aim;
    int32_t eligibility_queries = 0;
    int32_t age_queries = 0;
    int32_t aim_queries = 0;

    static bool read_eligible(void* context) {
        auto& frame = *static_cast<Frame*>(context);
        ++frame.eligibility_queries;
        return frame.eligible;
    }

    static std::optional<BlockingAxeHoldAges> read_ages(void* context) {
        auto& frame = *static_cast<Frame*>(context);
        ++frame.age_queries;
        return frame.ages;
    }

    static std::optional<BlockingAxeHoldAim> read_aim(void* context) {
        auto& frame = *static_cast<Frame*>(context);
        ++frame.aim_queries;
        return frame.aim;
    }
};

template <typename Float, typename Integer>
Float from_bits(Integer bits) {
    static_assert(sizeof(Float) == sizeof(Integer));
    Float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

} // namespace

int main() {
    BlockingAxeHold hold;
    std::string operation;
    while (std::cin >> operation) {
        bool window;
        std::cin >> window;
        Frame frame;
        auto action = BlockingAxeHoldAction::none;
        if (operation == "frame") {
            bool available, enabled, has_aim;
            int32_t duration;
            std::array<uint64_t, 4> position{};
            uint32_t yaw;
            std::cin >> available >> enabled >> duration >> frame.eligible >> frame.ages.current >> frame.ages.last_attack
                     >> has_aim >> position[0] >> position[1] >> position[2] >> position[3] >> yaw;
            if (has_aim) {
                frame.aim = BlockingAxeHoldAim{from_bits<double>(position[0]), from_bits<double>(position[1]),
                                               from_bits<double>(position[2]), from_bits<double>(position[3]),
                                               from_bits<float>(yaw)};
            }
            if (!available) {
                action = hold.reset();
            } else if (enabled) {
                action = hold.step(duration, {&frame, Frame::read_eligible, Frame::read_ages, Frame::read_aim});
            }
        } else if (operation == "loss") {
            action = hold.release();
        } else if (operation == "reset" || operation == "interlock" || operation == "inventory") {
            action = hold.reset();
        } else {
            return 1;
        }
        const auto intent = static_cast<int>(action);
        std::cout << intent << ' ' << hold.held() << ' ' << hold.press_age() << ' '
                  << frame.eligibility_queries << ' ' << frame.age_queries << ' ' << frame.aim_queries << ' '
                  << (window ? intent : 0) << '\n';
    }
}
