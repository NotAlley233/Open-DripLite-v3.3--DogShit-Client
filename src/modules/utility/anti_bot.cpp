#include "anti_bot.hpp"

namespace opendrip {

namespace {

std::string_view raw_name(std::string_view name) {
    return name.substr(0, name.find('\0'));
}

}

std::uint64_t player_exclusion_key(std::string_view name) noexcept {
    std::uint64_t key = 0;
    for (const char character : raw_name(name)) {
        key = key * 31 + static_cast<unsigned char>(character);
    }
    return key;
}

bool HudPlayerExclusions::observe(const PlayerExclusionRules& rules, std::string_view input,
                                  const PlayerExclusionQueries& queries) {
    const auto name = raw_name(input);
    const auto key = player_exclusion_key(name);
    const auto exclude = [&] {
        excluded_.insert(key);
        return true;
    };
    const auto fail_base_check = [&] {
        base_failures_.insert(key);
        return exclude();
    };
    if (base_failures_.find(key) != base_failures_.end()) {
        return exclude();
    }
    const auto pitch = queries.pitch(queries.context);
    if (!pitch) {
        return false;
    }
    if (*pitch < -90.0f || *pitch > 90.0f) {
        return fail_base_check();
    }
    const auto id = queries.entity_id(queries.context);
    if (!id) {
        return false;
    }
    if (static_cast<std::uint32_t>(*id) > 999999999u || name.empty() || name.size() > 18) {
        return fail_base_check();
    }

    const struct {
        PlayerExclusionCheck check;
        bool enabled;
        std::unordered_set<std::uint64_t>& history;
    } history_checks[]{
        {PlayerExclusionCheck::grounded, rules.require_grounded, seen_grounded_},
        {PlayerExclusionCheck::visible, rules.require_visible, seen_visible_},
        {PlayerExclusionCheck::movement, rules.require_movement, seen_moving_},
    };
    for (const auto& entry : history_checks) {
        if (!entry.enabled || entry.history.find(key) != entry.history.end()) {
            continue;
        }
        const auto passed = queries.passes(queries.context, entry.check);
        if (!passed) {
            return false;
        }
        if (!*passed) {
            return exclude();
        }
        entry.history.insert(key);
    }
    if (rules.require_roster) {
        const auto member = queries.passes(queries.context, PlayerExclusionCheck::roster);
        return member && (*member || exclude());
    }
    return true;
}

bool HudPlayerExclusions::contains(std::string_view name) const {
    return contains_key(player_exclusion_key(name));
}

bool HudPlayerExclusions::contains_key(std::uint64_t key) const {
    return excluded_.find(key) != excluded_.end();
}

bool HudPlayerExclusions::empty() const noexcept {
    return excluded_.empty();
}

void HudPlayerExclusions::clear_frame() noexcept {
    excluded_.clear();
}

void HudPlayerExclusions::reset() noexcept {
    base_failures_.clear();
    seen_grounded_.clear();
    seen_visible_.clear();
    seen_moving_.clear();
    clear_frame();
}

}
