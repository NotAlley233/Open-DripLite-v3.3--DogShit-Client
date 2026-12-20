#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace opendrip {

struct BlockingAxeCandidate {
    std::array<double, 3> position{};
    float health = 20.0f;
    bool local_player = false;
    bool dead = false;
    bool blocking = false;
    bool listed = false;
    bool teammate = false;
    bool classified = false;
};

struct BlockingAxeOptions {
    bool exclude_listed = false;
    bool exclude_teammates = false;
    bool exclude_classified = false;
};

struct BlockingAxeFrame {
    std::array<double, 3> position{};
    float yaw = 0.0f;
    std::vector<BlockingAxeCandidate> players;
    std::array<bool, 9> usable_axes{};
};

constexpr int32_t blocking_axe_no_slot = -1;
constexpr int32_t blocking_axe_restore = -2;

std::optional<std::size_t> select_blocking_axe_target(const BlockingAxeFrame& frame) noexcept;
int32_t select_blocking_axe(const BlockingAxeOptions& options, const BlockingAxeFrame& frame) noexcept;

class BlockingAxe {
public:
    std::optional<int32_t> apply(int32_t decision, int32_t selected_slot) noexcept;
    void clear() noexcept { active_ = false; }
    void reset() noexcept;
    bool active() const noexcept { return active_; }

private:
    int32_t saved_slot_ = blocking_axe_no_slot;
    bool active_ = false;
};

}
