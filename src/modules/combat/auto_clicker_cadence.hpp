#pragma once

#include <array>
#include <cstdint>

namespace opendrip {

enum class Module7Button { left, right };

struct Module7CadenceOptions {
    int32_t mode = 0;
    bool short_release = false;
};

struct Module7CadenceInputs {
    bool container_open = false;
    bool nearby = false;
    bool target_hurt = false;
    bool attack_delay_gate = false;
};

struct Module7CadenceSources {
    void* context;
    double (*unit)(void*);
    double (*rate_mix)(void*, Module7Button, bool pressed);
    double (*hold_fraction)(void*);
    uint64_t (*millis)(void*);
};

struct Module7ClickInterval {
    uint64_t start = 0;
    uint64_t delay = 0;
    float rate = 0;
    float hold_fraction = 0;
};

struct Module7Cadence {
    std::array<Module7ClickInterval, 2> intervals{};
    int32_t remaining = 0;
    std::array<float, 2> restart_chance{0.05f, 0.03f};
    bool slow_run = false;
    bool last_run_nearby = false;
    bool short_release_phase = false;

    void reschedule(Module7Button button, bool pressed, float rate, const Module7CadenceOptions& options,
                    const Module7CadenceInputs& inputs, const Module7CadenceSources& sources);
};

}
