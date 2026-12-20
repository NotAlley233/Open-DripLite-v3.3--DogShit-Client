#include <opendrip/client.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <thread>

namespace {

void check(bool condition, const char* expression, int line) {
    if (!condition) {
        std::fprintf(stderr, "line %d: %s\n", line, expression);
        std::exit(1);
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

template<class Function>
Function symbol(HMODULE dll, const char* name) {
    FARPROC address = GetProcAddress(dll, name);
    CHECK(address != nullptr);
    Function result;
    static_assert(sizeof(result) == sizeof(address));
    std::memcpy(&result, &address, sizeof(result));
    return result;
}

struct Settings {
    float gamma = 0.5f;
    float cache = gamma;
    unsigned reads = 0;
    unsigned writes = 0;
    bool fail_read = false;
    bool fail_write = false;
    decltype(&opendrip_stop) nested_stop = nullptr;
};

int read_gamma(void* context, float* value) {
    auto& settings = *static_cast<Settings*>(context);
    ++settings.reads;
    if (settings.fail_read) {
        return 0;
    }
    *value = settings.gamma;
    return 1;
}

int write_gamma(void* context, float value) {
    auto& settings = *static_cast<Settings*>(context);
    if (settings.nested_stop) {
        CHECK(settings.nested_stop() == OPENDRIP_BUSY);
    }
    if (settings.fail_write) {
        return 0;
    }
    ++settings.writes;
    settings.gamma = settings.cache = value;
    return 1;
}

}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    const HMODULE dll = LoadLibraryA(argv[1]);
    CHECK(dll != nullptr);
    const auto start = symbol<decltype(&opendrip_start)>(dll, "opendrip_start");
    const auto tick = symbol<decltype(&opendrip_frame)>(dll, "opendrip_frame");
    const auto stop = symbol<decltype(&opendrip_stop)>(dll, "opendrip_stop");

    Settings settings;
    const OpenDripHostV1 host{sizeof(OpenDripHostV1), &settings, read_gamma, write_gamma};
    OpenDripFrameV1 frame{sizeof(OpenDripFrameV1), 3, 0.125, 1, 1, 1, 1};
    CHECK(stop() == OPENDRIP_NOT_STARTED);
    CHECK(tick(&frame) == OPENDRIP_NOT_STARTED);
    CHECK(start(nullptr) == OPENDRIP_INVALID_ARGUMENT);
    CHECK(start(&host) == OPENDRIP_OK);
    CHECK(start(&host) == OPENDRIP_ALREADY_STARTED);
    settings.nested_stop = stop;

    std::thread wrong_thread([&] {
        CHECK(tick(&frame) == OPENDRIP_WRONG_THREAD);
        CHECK(stop() == OPENDRIP_WRONG_THREAD);
    });
    wrong_thread.join();

    frame.phase = 1;
    CHECK(tick(&frame) == OPENDRIP_OK);
    frame.phase = 3;
    frame.has_world = 0;
    CHECK(tick(&frame) == OPENDRIP_OK);
    CHECK(settings.reads == 0 && settings.writes == 0);
    frame.has_world = 1;

    settings.fail_read = true;
    CHECK(tick(&frame) == OPENDRIP_HOST_FAILURE);
    settings.fail_read = false;
    CHECK(tick(&frame) == OPENDRIP_OK && settings.cache == 1.75f);
    settings.fail_write = true;
    CHECK(tick(&frame) == OPENDRIP_HOST_FAILURE && settings.cache == 1.75f);
    settings.fail_write = false;
    CHECK(tick(&frame) == OPENDRIP_OK && settings.cache == 3.0f);

    frame.elapsed_seconds = 1.5;
    CHECK(tick(&frame) == OPENDRIP_OK && settings.cache == 18.0f);
    CHECK(tick(&frame) == OPENDRIP_OK && settings.cache == 18.0f);
    settings.gamma = 10.0f;
    CHECK(tick(&frame) == OPENDRIP_OK && settings.cache == 15.0f);
    settings.gamma = std::numeric_limits<float>::quiet_NaN();
    const unsigned writes = settings.writes;
    CHECK(tick(&frame) == OPENDRIP_OK && settings.writes == writes);

    frame.brightness = 0;
    CHECK(tick(&frame) == OPENDRIP_OK && settings.cache == 3.0f);
    CHECK(tick(&frame) == OPENDRIP_OK && settings.cache == 0.5f);
    settings.gamma = 0.75f;
    frame.brightness = 1;
    frame.elapsed_seconds = 0.125;
    CHECK(tick(&frame) == OPENDRIP_OK && settings.cache == 2.0f);
    settings.fail_write = true;
    CHECK(stop() == OPENDRIP_HOST_FAILURE && settings.cache == 2.0f);
    settings.fail_write = false;
    CHECK(stop() == OPENDRIP_OK && settings.cache == 0.75f);
    CHECK(tick(&frame) == OPENDRIP_NOT_STARTED);

    CHECK(start(&host) == OPENDRIP_OK);
    settings.gamma = -1.0f;
    CHECK(tick(&frame) == OPENDRIP_OK && settings.cache == 15.0f);
    CHECK(stop() == OPENDRIP_OK && settings.cache == 15.0f);
    CHECK(FreeLibrary(dll));
}
