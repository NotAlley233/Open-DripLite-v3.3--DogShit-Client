#include "scheduled_window_events.hpp"

#include <iostream>
#include <string>

using namespace opendrip;

namespace {

struct Host {
    int64_t micros = 0;
    int64_t stride = 0;
    int32_t clock_reads = 0;
    bool selectable = true;

    static uint64_t now(void* context) {
        auto& host = *static_cast<Host*>(context);
        const auto millis = static_cast<uint64_t>(host.micros / 1000);
        host.micros += host.stride;
        ++host.clock_reads;
        return millis;
    }

    static void send(void*, ScheduledWindowMessage message) {
        std::cout << " message " << message.id << ' ' << message.wparam << ' ' << message.lparam;
    }

    static bool select(void* context, int32_t slot) {
        const bool selectable = static_cast<Host*>(context)->selectable;
        std::cout << " selected " << slot << ' ' << selectable;
        return selectable;
    }
};

ScheduledWindowEvent read_event(uint64_t now_millis) {
    uint64_t delay;
    ScheduledWindowEvent event{};
    std::cin >> delay >> event.virtual_key >> event.pressed >> event.source;
    event.deadline_millis = now_millis + delay;
    return event;
}

} // namespace

int main() {
    ScheduledWindowEvents queue;
    std::string operation;
    while (std::cin >> operation) {
        int64_t micros;
        std::cin >> micros;
        if (operation == "enqueue") {
            if (!queue.enqueue(read_event(static_cast<uint64_t>(micros / 1000)))) {
                return 1;
            }
        } else if (operation == "batch") {
            std::size_t count;
            std::cin >> count;
            std::vector<ScheduledWindowEvent> events(count);
            for (auto& event : events) {
                event = read_event(static_cast<uint64_t>(micros / 1000));
            }
            if (!queue.enqueue(events.data(), events.size())) {
                return 1;
            }
        } else if (operation == "dispatch") {
            Host host;
            host.micros = micros;
            unsigned int gates;
            int32_t cursor_x, cursor_y;
            std::cin >> host.stride >> gates >> cursor_x >> cursor_y >> host.selectable;
            const bool ready = (gates & 0x0Fu) == 0x0Fu && (gates & 0x70u) != 0;
            queue.dispatch({&host, ready, (gates & 0x10u) != 0, cursor_x, cursor_y,
                            Host::now, Host::send, Host::select});
            std::cout << " clock " << host.clock_reads;
        } else {
            return 1;
        }
        std::cout << " pending " << !queue.empty() << '\n';
    }
}
