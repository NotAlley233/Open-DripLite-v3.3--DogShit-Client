#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

namespace opendrip {

struct FrameStageSample {
    double elapsed_seconds = 0;
    int32_t steps = 0;

    bool due() const noexcept { return steps > 0; }
};

class FrameElapsedClock {
public:
    template <typename ReadFallbackSeconds, typename ReadFrequency, typename ReadCounter>
    void reset(const ReadFallbackSeconds& read_fallback_seconds, const ReadFrequency& read_frequency,
               const ReadCounter& read_counter) noexcept {
        frequency_ = read_frequency();
        const auto counter = read_counter();
        if (frequency_ <= 0 || !counter) {
            frequency_ = 0;
        }
        previous_seconds_ = frequency_ > 0 ? seconds(*counter) : read_fallback_seconds();
    }

    template <typename ReadFallbackSeconds, typename ReadCounter>
    std::optional<double> sample(const ReadFallbackSeconds& read_fallback_seconds,
                                 const ReadCounter& read_counter) noexcept {
        if (frequency_ == 0) {
            return difference(read_fallback_seconds());
        }
        const auto counter = read_counter();
        return counter ? std::optional{difference(seconds(*counter))} : std::nullopt;
    }

private:
    double seconds(int64_t counter) const noexcept {
        return static_cast<double>(counter) / static_cast<double>(frequency_);
    }

    double difference(double now_seconds) noexcept {
        return now_seconds - std::exchange(previous_seconds_, now_seconds);
    }

    int64_t frequency_ = 0;
    double previous_seconds_ = 0;
};

class FrameStageClock {
public:
    explicit FrameStageClock(double rate) noexcept : rate_(rate) {}

    template <typename ReadFallbackSeconds, typename ReadFrequency, typename ReadCounter>
    void reset(const ReadFallbackSeconds& read_fallback_seconds, const ReadFrequency& read_frequency,
               const ReadCounter& read_counter) noexcept {
        elapsed_.reset(read_fallback_seconds, read_frequency, read_counter);
        fractional_steps_ = 0;
    }

    template <typename ReadFallbackSeconds, typename ReadCounter>
    FrameStageSample sample(const ReadFallbackSeconds& read_fallback_seconds, const ReadCounter& read_counter) noexcept {
        const auto elapsed_seconds = elapsed_.sample(read_fallback_seconds, read_counter);
        if (!elapsed_seconds) {
            return {};
        }
        const double total_steps = *elapsed_seconds * rate_ + fractional_steps_;
        const double whole_steps = std::trunc(total_steps);
        constexpr auto minimum = std::numeric_limits<int32_t>::min();
        constexpr auto maximum = std::numeric_limits<int32_t>::max();
        const auto steps = whole_steps >= minimum && whole_steps <= maximum
            ? static_cast<int32_t>(whole_steps) : minimum;
        fractional_steps_ = total_steps - steps;
        return {*elapsed_seconds, std::min(steps, 10)};
    }

private:
    FrameElapsedClock elapsed_;
    double rate_;
    double fractional_steps_ = 0;
};

struct FrameStageSamples {
    FrameStageSample phase6;
    FrameStageSample phase5;
    FrameStageSample phase4;
};

class FrameStageTimers {
public:
    template <typename ReadFallbackSeconds, typename ReadFrequency, typename ReadCounter>
    void reset(const ReadFallbackSeconds& read_fallback_seconds, const ReadFrequency& read_frequency,
               const ReadCounter& read_counter) noexcept {
        phase4_.reset(read_fallback_seconds, read_frequency, read_counter);
        phase5_.reset(read_fallback_seconds, read_frequency, read_counter);
        phase6_.reset(read_fallback_seconds, read_frequency, read_counter);
    }

    template <typename ReadFallbackSeconds, typename ReadCounter>
    FrameStageSamples sample(const ReadFallbackSeconds& read_fallback_seconds, const ReadCounter& read_counter) noexcept {
        return {phase6_.sample(read_fallback_seconds, read_counter),
                phase5_.sample(read_fallback_seconds, read_counter),
                phase4_.sample(read_fallback_seconds, read_counter)};
    }

private:
    FrameStageClock phase4_{500};
    FrameStageClock phase5_{100};
    FrameStageClock phase6_{20};
};

}
