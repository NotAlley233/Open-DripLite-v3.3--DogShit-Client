#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_set>

namespace opendrip {

struct PlayerExclusionRules {
    bool require_roster = false;
    bool require_visible = false;
    bool require_grounded = false;
    bool require_movement = false;
};

enum class PlayerExclusionCheck { grounded, visible, movement, roster };

std::uint64_t player_exclusion_key(std::string_view name) noexcept;

struct PlayerExclusionQueries {
    void* context;
    std::optional<float> (*pitch)(void*);
    std::optional<std::int32_t> (*entity_id)(void*);
    std::optional<bool> (*passes)(void*, PlayerExclusionCheck);
};

class HudPlayerExclusions {
public:
    bool observe(const PlayerExclusionRules& rules, std::string_view name, const PlayerExclusionQueries& queries);
    bool contains(std::string_view name) const;
    bool contains_key(std::uint64_t key) const;
    bool empty() const noexcept;
    void clear_frame() noexcept;
    void reset() noexcept;

private:
    std::unordered_set<std::uint64_t> base_failures_;
    std::unordered_set<std::uint64_t> seen_grounded_;
    std::unordered_set<std::uint64_t> seen_visible_;
    std::unordered_set<std::uint64_t> seen_moving_;
    std::unordered_set<std::uint64_t> excluded_;
};

}
