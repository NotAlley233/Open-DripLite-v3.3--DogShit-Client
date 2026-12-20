#pragma once

#include <cstdint>

namespace opendrip {

// These are independent of the public 0/1 settings families. The selector
// is the value used by the game's bridges in the captured client.
enum class HostMapping : uint8_t {
    legacy_notch, legacy_mojang, legacy_srg,
    modern_notch, modern_mojang, modern_srg, modern_intermediary,
};

struct HostProfile {
    HostMapping mapping = HostMapping::legacy_notch;
    uint8_t selector = 15;

    constexpr bool operator==(HostProfile other) const noexcept {
        return mapping == other.mapping && selector == other.selector;
    }
};

constexpr bool host_is_legacy(HostMapping mapping) noexcept {
    return mapping == HostMapping::legacy_notch || mapping == HostMapping::legacy_mojang ||
           mapping == HostMapping::legacy_srg;
}

constexpr const char* host_mapping_name(HostMapping mapping) noexcept {
    switch (mapping) {
        case HostMapping::legacy_notch: return "legacy_notch";
        case HostMapping::legacy_mojang: return "legacy_mcp";
        case HostMapping::legacy_srg: return "legacy_srg";
        case HostMapping::modern_notch: return "modern_notch";
        case HostMapping::modern_mojang: return "modern_mojang";
        case HostMapping::modern_srg: return "modern_srg";
        case HostMapping::modern_intermediary: return "modern_intermediary";
    }
    return nullptr;
}

constexpr bool valid_host_profile(HostProfile profile) noexcept {
    const auto s = profile.selector;
    if (host_is_legacy(profile.mapping)) return s == 13 || s == 15 || s == 23;
    if (profile.mapping == HostMapping::modern_notch && s < 47) return false;
    return host_mapping_name(profile.mapping) &&
           (s == 37 || s == 40 || s == 43 || s == 44 || s == 45 || s == 47 ||
            s == 49 || s == 50 || s == 51 || s == 53 || s == 54);
}

} // namespace opendrip
