#pragma once

#include <opendrip/control.h>

#include <algorithm>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
#include <vector>
#include "field_snapshot.hpp"

namespace opendrip::control {

inline std::wstring pipe_name(uint32_t pid) {
    return L"\\\\.\\pipe\\OpenDrip.Control." + std::to_wstring(pid);
}

struct Reply {
    int status = OPENDRIP_HOST_FAILURE;
    OpenDripControlStateV1 state{};
};

inline std::string encode(const Reply& reply) {
    const auto& s = reply.state;
    const auto& h = s.hud;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<float>::max_digits10)
        << "STATE 1 " << reply.status << ' ' << s.version << ' ' << s.session << ' ' << s.revision << ' '
        << h.scale << ' ' << h.accent_red << ' ' << h.accent_green << ' ' << h.accent_blue << ' ' << h.mode << ' '
        << unsigned(h.show_fps) << ' ' << unsigned(h.show_notices) << ' ' << unsigned(h.rounded) << ' '
        << unsigned(h.effects) << ' ' << unsigned(h.lowercase_notices) << ' ' << unsigned(s.hud_enabled) << '\n';
    return out.str();
}

inline bool decode(const std::string& text, Reply& reply) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    std::string kind, extra;
    int protocol;
    unsigned fps, notices, rounded, effects, lowercase, hud;
    auto& s = reply.state;
    auto& h = s.hud;
    if (!(in >> kind >> protocol >> reply.status >> s.version >> s.session >> s.revision >>
          h.scale >> h.accent_red >> h.accent_green >> h.accent_blue >> h.mode >>
          fps >> notices >> rounded >> effects >> lowercase >> hud) || (in >> extra) ||
        kind != "STATE" || protocol != 1 || fps > 255 || notices > 255 || rounded > 255 ||
        effects > 255 || lowercase > 255 || hud > 1 || reply.status < 0 || reply.status > OPENDRIP_BUSY) {
        return false;
    }
    s.size = sizeof(s);
    h.size = sizeof(h);
    h.show_fps = static_cast<uint8_t>(fps);
    h.show_notices = static_cast<uint8_t>(notices);
    h.rounded = static_cast<uint8_t>(rounded);
    h.effects = static_cast<uint8_t>(effects);
    h.lowercase_notices = static_cast<uint8_t>(lowercase);
    s.hud_enabled = static_cast<uint8_t>(hud);
    return true;
}

inline Reply execute(const std::string& request) {
    Reply reply;
    reply.state.size = sizeof(reply.state);
    reply.state.version = -1;
    std::istringstream in(request);
    std::string action, extra;
    int protocol = 0;
    in >> action >> protocol;
    if (protocol == 1 && action == "GET" && !(in >> extra)) {
        reply.status = opendrip_jvm_get_control_state(&reply.state);
    } else if (protocol == 1 && action == "FPS") {
        int version;
        uint64_t session;
        unsigned enabled;
        if ((in >> version >> session >> enabled) && !(in >> extra) && enabled <= 1) {
            reply.status = opendrip_jvm_patch_show_fps(version, session, static_cast<uint8_t>(enabled), &reply.state);
        } else {
            reply.status = OPENDRIP_INVALID_ARGUMENT;
        }
    } else if (protocol == 1 && action == "DEBUG") {
        std::string command;
        std::getline(in, command);
        const auto first = command.find_first_not_of(" \t");
        reply.status = opendrip_jvm_debug_command(
            first == std::string::npos ? "" : command.c_str() + first);
    } else {
        reply.status = OPENDRIP_INVALID_ARGUMENT;
    }
    return reply;
}

struct FieldsReply {
    Reply reply;
    unsigned protocol = 0;
    NetworkDelayStatus network_delay = NetworkDelayStatus::unknown;
    HostInfo host{};
    std::vector<OpenDripControlValueV1> values;
};

inline constexpr unsigned network_delay_protocol = 28;
inline constexpr unsigned host_profile_protocol = 29;
inline constexpr unsigned palette_inheritance_protocol = 30;
inline constexpr unsigned field_protocol = palette_inheritance_protocol;
inline constexpr size_t reply_buffer_size = 32768;
static_assert(static_cast<size_t>(Field::friends_middle_button) == OPENDRIP_CONTROL_MAX_FIELDS);

inline size_t wire_field_count(unsigned protocol) {
    if (protocol == 1) return static_cast<size_t>(Field::chat_enabled);
    if (protocol == 2) return static_cast<size_t>(Field::bed_labels_enabled);
    if (protocol == 3) return static_cast<size_t>(Field::fireball_enabled);
    if (protocol == 4) return static_cast<size_t>(Field::radar_enabled);
    if (protocol == 5) return static_cast<size_t>(Field::trajectory_enabled);
    if (protocol == 6) return static_cast<size_t>(Field::hud_badge);
    if (protocol == 7) return static_cast<size_t>(Field::hud_module_list);
    if (protocol == 8) return OPENDRIP_CONTROL_MAX_FIELDS;
    if (protocol == 9) return static_cast<size_t>(Field::chat_local_messages);
    if (protocol == 10) return static_cast<size_t>(Field::item_esp_enabled);
    if (protocol == 11) return static_cast<size_t>(Field::tracers_enabled);
    if (protocol == 12) return static_cast<size_t>(Field::chams_enabled);
    if (protocol == 13) return static_cast<size_t>(Field::block_esp_enabled);
    if (protocol == 14) return static_cast<size_t>(Field::player_esp_enabled);
    if (protocol == 15) return static_cast<size_t>(Field::anti_bot_enabled);
    if (protocol == 16) return static_cast<size_t>(Field::auto_soup_enabled);
    if (protocol == 17) return static_cast<size_t>(Field::sprint_reset_enabled);
    if (protocol == 18) return static_cast<size_t>(Field::macros_enabled);
    if (protocol == 19) return static_cast<size_t>(Field::triggerbot_enabled);
    if (protocol == 20) return static_cast<size_t>(Field::hud_drop_shadow); // protocol 20 field count
    if (protocol == 21) return static_cast<size_t>(Field::fake_lag_bidirectional); // protocol 21 field count
    if (protocol == 22) return static_cast<size_t>(Field::misplace_disadvantage_mode); // protocol 22 field count
    if (protocol == 23) return static_cast<size_t>(Field::trajectory_override_colors); // protocol 23 field count
    if (protocol == 24) return static_cast<size_t>(Field::reach_require_chase); // protocol 24 field count
    if (protocol == 25) return static_cast<size_t>(Field::refill_warning); // protocol 25 field count
    if (protocol == 26) return static_cast<size_t>(Field::hud_key_sprint_reset);
    if (protocol >= 27 && protocol <= field_protocol) return definitions.size();
    return 0;
}

inline std::string encode_fields(unsigned protocol, int status, const FieldSnapshot& fields) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    const auto count = std::min<size_t>(fields.count, wire_field_count(protocol));
    out << encode({status, fields.state}) << "FIELDS " << protocol << ' ' << count << '\n';
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    for (size_t i = 0; i < count; ++i) {
        const auto& value = fields.values[i];
        out << value.field << ' ' << unsigned(value.known) << ' ' << value.value << '\n';
    }
    if (protocol >= network_delay_protocol) {
        out << "NIO " << static_cast<unsigned>(fields.network_delay) << '\n';
    }
    if (protocol >= host_profile_protocol) {
        out << "HOST " << unsigned(fields.host.profile.selector) << ' '
            << static_cast<unsigned>(fields.host.profile.mapping) << ' '
            << static_cast<unsigned>(fields.host.source) << '\n';
    }
    return out.str();
}

inline bool decode_fields(const std::string& text, FieldsReply& result) {
    const auto split = text.find('\n');
    if (split == std::string::npos || !decode(text.substr(0, split), result.reply)) return false;
    std::istringstream in(text.substr(split + 1));
    in.imbue(std::locale::classic());
    std::string marker, extra;
    unsigned protocol, count;
    if (!(in >> marker >> protocol >> count) || marker != "FIELDS") return false;
    const auto maximum = wire_field_count(protocol);
    if (!maximum || count > maximum || (result.reply.status == OPENDRIP_OK && count != maximum)) return false;
    result.protocol = protocol;
    result.network_delay = NetworkDelayStatus::unknown;
    result.host = {};
    result.values.clear();
    for (unsigned i = 0; i < count; ++i) {
        unsigned id, known;
        double value;
        if (!(in >> id >> known >> value) || id != i || known > 1 || !std::isfinite(value)) return false;
        result.values.push_back({id, static_cast<uint8_t>(known), value});
    }
    if (protocol >= network_delay_protocol) {
        unsigned status;
        if (!(in >> marker >> status) || marker != "NIO" ||
            status > static_cast<unsigned>(NetworkDelayStatus::filter_configured)) return false;
        result.network_delay = static_cast<NetworkDelayStatus>(status);
    }
    if (protocol >= host_profile_protocol) {
        unsigned selector, mapping, source;
        if (!(in >> marker >> selector >> mapping >> source) || marker != "HOST" ||
            selector > 255 || mapping > static_cast<unsigned>(HostMapping::modern_intermediary) ||
            source > static_cast<unsigned>(SelectionSource::requested)) return false;
        const HostProfile profile{static_cast<HostMapping>(mapping), static_cast<uint8_t>(selector)};
        if (source == 0) {
            if (result.reply.status == OPENDRIP_OK || selector || mapping) return false;
        } else if (!valid_host_profile(profile) ||
                   result.reply.state.version != (host_is_legacy(profile.mapping) ? 0 : 1)) {
            return false;
        }
        result.host = {profile, static_cast<SelectionSource>(source)};
    }
    return !(in >> extra);
}

inline std::string respond_request(const std::string& request) {
    std::istringstream in(request);
    in.imbue(std::locale::classic());
    std::string action, extra;
    unsigned protocol = 0;
    in >> action >> protocol;
    if (action == "CHAT") {
        Reply reply{OPENDRIP_INVALID_ARGUMENT};
        const auto end = request.find('\n');
        if (protocol != 1 || end == std::string::npos) return encode(reply);
        std::istringstream header(request.substr(0, end));
        uint64_t session = 0;
        if (!(header >> action >> protocol >> session) || (header >> extra) || !session) return encode(reply);
        std::string response;
        reply.status = chat_messages(session, std::string_view(request).substr(end + 1), response);
        return encode(reply) + response;
    }
    if (action != "FIELDS" && action != "SET" && action != "INHERIT") return encode(execute(request));
    FieldSnapshot fields{};
    fields.state.version = -1;
    int status = OPENDRIP_INVALID_ARGUMENT;
    const auto maximum = wire_field_count(protocol);
    if (maximum && action == "FIELDS" && !(in >> extra)) {
        status = get_fields(fields);
    } else if (maximum && action == "INHERIT" && protocol >= palette_inheritance_protocol) {
        int version;
        uint64_t session;
        uint32_t field;
        if ((in >> version >> session >> field) && !(in >> extra) && field < maximum) {
            status = inherit_trajectory_channel(version, session, field, fields);
        }
    } else if (maximum && action == "SET") {
        int version;
        uint64_t session;
        uint32_t field;
        double value;
        if ((in >> version >> session >> field >> value) && !(in >> extra) && field < maximum) {
            status = patch_field(version, session, field, value, fields);
        }
    }
    return encode_fields(maximum ? protocol : 1, status, fields);
}

}
