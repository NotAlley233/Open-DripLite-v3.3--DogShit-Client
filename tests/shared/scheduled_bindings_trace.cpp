#include "scheduled_bindings.hpp"

#include <iostream>
#include <map>
#include <string>

using namespace opendrip;

namespace {

struct Host {
    std::map<int32_t, int32_t> codes;
    int64_t micros = 0;
    int64_t stride = 0;

    static uint64_t read_millis(void* context) {
        auto& host = *static_cast<Host*>(context);
        const auto millis = static_cast<uint64_t>(host.micros / 1000);
        std::cout << " clock " << millis;
        host.micros += host.stride;
        return millis;
    }

    static int32_t scan_code(void* context, int32_t slot) {
        const auto& codes = static_cast<Host*>(context)->codes;
        const auto entry = codes.find(slot);
        return entry != codes.end() ? entry->second : 0;
    }

    static void set_binding(void*, int32_t slot, bool pressed) {
        std::cout << " direct " << slot << ' ' << pressed;
    }

    static void send_scan_codes(void*, const std::vector<ScheduledScanInput>& inputs) {
        std::cout << " scan " << inputs.size();
        for (const auto& key : inputs) {
            std::cout << ' ' << key.code << ' ' << key.pressed;
        }
    }
};

} // namespace

int main() {
    ScheduledBindings queue;
    Host host;
    std::string operation;
    while (std::cin >> operation) {
        if (operation == "code") {
            int32_t slot, code;
            std::cin >> slot >> code;
            host.codes[slot] = code;
            continue;
        }
        int64_t micros;
        std::cin >> micros;
        const auto millis = static_cast<uint64_t>(micros / 1000);
        if (operation == "enqueue") {
            uint64_t delay;
            int32_t slot;
            bool pressed, scan_code_only;
            std::cin >> delay >> slot >> pressed >> scan_code_only;
            queue.enqueue({millis + delay, slot, pressed, scan_code_only});
        } else if (operation == "dispatch" || operation == "dispatch_clock") {
            unsigned int gates;
            bool direct, capable;
            std::cin >> gates >> direct >> capable;
            const bool ready = (gates & 0x0Fu) == 0x0Fu && (gates & 0x70u) != 0;
            const ScheduledBindingHost callbacks{&host, ready, direct && capable,
                                                 Host::scan_code, Host::set_binding, Host::send_scan_codes};
            if (operation == "dispatch_clock") {
                host.micros = micros;
                std::cin >> host.stride;
                queue.dispatch(callbacks, Host::read_millis);
            } else {
                queue.dispatch(millis, callbacks);
            }
        } else {
            return 1;
        }
        std::cout << " pending " << !queue.empty() << '\n';
    }
}
