#pragma once

#include <opendrip/control.h>
#include <string>
#include "fields.hpp"
#include "../jvm/host_profile.hpp"

namespace opendrip::control {

enum class NetworkDelayStatus : unsigned {
    unknown,
    binding_unavailable,
    filter_unset,
    filter_configured,
};

enum class SelectionSource : unsigned { unknown, signature, shared, requested };

struct HostInfo {
    HostProfile profile{HostMapping::legacy_notch, 0};
    SelectionSource source = SelectionSource::unknown;
};

// The DLL and its console can extend the wire protocol while the exported V1
// C struct continues to hold the original 128 field IDs.
struct FieldSnapshot {
    OpenDripControlStateV1 state{};
    uint32_t count = 0;
    NetworkDelayStatus network_delay = NetworkDelayStatus::unknown;
    HostInfo host{};
    std::array<OpenDripControlValueV1, definitions.size()> values{};
};

int get_fields(FieldSnapshot& result);
int patch_field(int32_t version, uint64_t session, uint32_t id, double value, FieldSnapshot& result);
int inherit_trajectory_channel(int32_t version, uint64_t session, uint32_t id, FieldSnapshot& result);
int chat_messages(uint64_t session, std::string_view message, std::string& response);

}
