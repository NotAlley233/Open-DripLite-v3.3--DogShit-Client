#include "jvm/window_input_queue.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

namespace {

void check(bool condition, const char* expression, int line) {
    if (!condition) {
        std::fprintf(stderr, "line %d: %s\n", line, expression);
        std::exit(1);
    }
}

#define CHECK(condition) check((condition), #condition, __LINE__)

} // namespace

int main() {
    using opendrip::WindowInputHandler;
    using opendrip::WindowInputMessage;
    using opendrip::WindowInputQueue;
    WindowInputQueue queue;
    CHECK(queue.size() == 0);

    const auto window = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1234));
    const WindowInputMessage first{WindowInputHandler::trail, window, WM_KEYUP, 'A', 7};
    const WindowInputMessage second{WindowInputHandler::panel, window, WM_CHAR, 65, 9};
    CHECK(queue.push(first));
    CHECK(queue.push(second));
    CHECK(queue.size() == 2);
    WindowInputMessage out{};
    CHECK(queue.pop(out));
    CHECK(out.handler == WindowInputHandler::trail && out.window == window && out.message == WM_KEYUP &&
          out.wparam == 'A' && out.lparam == 7);
    CHECK(queue.pop(out));
    CHECK(out.handler == WindowInputHandler::panel && out.message == WM_CHAR && out.wparam == 65);
    CHECK(!queue.pop(out));

    for (std::size_t index = 0; index < WindowInputQueue::capacity; ++index) {
        CHECK(queue.push({static_cast<WindowInputHandler>(index & 3u), window, WM_MOUSEMOVE,
                          static_cast<WPARAM>(index), static_cast<LPARAM>(index * 3)}));
    }
    CHECK(queue.size() == WindowInputQueue::capacity);
    CHECK(!queue.push({WindowInputHandler::item, window, WM_KEYDOWN, 1, 2}));
    CHECK(queue.size() == WindowInputQueue::capacity);
    for (std::size_t index = 0; index < WindowInputQueue::capacity; ++index) {
        CHECK(queue.pop(out));
        CHECK(out.wparam == index && out.lparam == static_cast<LPARAM>(index * 3));
    }
    CHECK(queue.size() == 0);
    CHECK(!queue.pop(out));

    queue.clear();
    CHECK(queue.size() == 0);

    constexpr std::size_t messages = 20000;
    std::atomic<bool> producer_done{false};
    std::thread producer([&] {
        std::size_t next = 0;
        while (next < messages) {
            const WindowInputMessage message{WindowInputHandler::view, window, WM_MOUSEMOVE,
                                             static_cast<WPARAM>(next), 0};
            if (queue.push(message)) {
                ++next;
            } else {
                std::this_thread::yield();
            }
        }
        producer_done.store(true, std::memory_order_release);
    });
    std::vector<std::size_t> received;
    received.reserve(messages);
    while (received.size() < messages) {
        if (queue.pop(out)) {
            CHECK(out.handler == WindowInputHandler::view && out.message == WM_MOUSEMOVE);
            received.push_back(static_cast<std::size_t>(out.wparam));
        } else {
            std::this_thread::yield();
        }
    }
    producer.join();
    CHECK(producer_done.load(std::memory_order_acquire));
    CHECK(received.size() == messages);
    for (std::size_t index = 0; index < messages; ++index) {
        CHECK(received[index] == index);
    }
    CHECK(queue.size() == 0);
    std::puts("window input queue state passed");
    return 0;
}
