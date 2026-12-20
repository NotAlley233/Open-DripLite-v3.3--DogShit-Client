#include "modules/combat/secondary_activity.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

}

int main() {
    try {
        opendrip::SecondaryActivity activity;
        require(!activity.active(0), "fresh activity is active");
        require(activity.published() == 0, "fresh activity published a time");

        activity.publish(1000);
        require(activity.published() == 1000, "published time changed");
        require(activity.active(1000), "same millisecond is inactive");
        require(activity.active(1200), "200 millisecond boundary is inactive");
        require(!activity.active(1201), "201 millisecond boundary is active");
        require(!activity.active(999), "future time is active");

        activity.publish(0);
        require(!activity.active(0), "zero time is active");
        require(activity.published() == 0, "zero time was not stored");

        activity.publish(5000);
        require(activity.active(5000) && activity.active(5200), "second window is inactive");
        require(!activity.active(5201), "second 201 millisecond boundary is active");
        std::cout << "secondary activity 200 ms window passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
