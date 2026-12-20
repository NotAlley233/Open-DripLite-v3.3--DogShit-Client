#include "jvm/scheduled_window_route.hpp"

#include <iostream>

int main() {
    int32_t slot = 0;
    int32_t mode = 0;
    UINT message = 0;
    int32_t key = 0;
    while (std::cin >> slot >> mode >> message >> key) {
        opendrip::ScheduledWindowRoute route;
        route.set_modal_filter(slot, mode);
        std::cout << route.modal_filter(key) << ' ' << route.suppress_modal_message(message, key) << '\n';
    }
}
