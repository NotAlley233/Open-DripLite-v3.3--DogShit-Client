#pragma once

#include "pipe_client.hpp"

#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>

namespace opendrip::control {

struct SavedFields { std::map<uint32_t, double> values; };

inline bool activation(const Definition& field) {
    const std::string_view id(field.id);
    return field.field == Field::hud_module_list || field.field == Field::options_inputs_enabled ||
           (id.size() >= 8 && id.substr(id.size() - 8) == ".enabled");
}

// The client derives these two module switches from the union of their
// components. Removing the last active component turns later edits into drafts.
inline bool component_switch(Field field) {
    switch (field) {
        case Field::auto_item_axe_switch:
        case Field::auto_item_axe_hold:
        case Field::auto_item_water:
        case Field::auto_item_lava:
        case Field::auto_item_weapon:
        case Field::auto_item_tool:
        case Field::player_esp_world_boxes:
        case Field::player_esp_skeleton:
        case Field::player_esp_screen_box:
        case Field::player_esp_screen_armor:
        case Field::player_esp_screen_held:
        case Field::player_esp_screen_health:
            return true;
        default:
            return false;
    }
}

inline double canonical(const Definition& field, double value) {
    return field.type == FieldType::number ? static_cast<float>(value) : value;
}

inline const char* network_delay_name(NetworkDelayStatus status) {
    switch (status) {
        case NetworkDelayStatus::binding_unavailable: return "binding_unavailable";
        case NetworkDelayStatus::filter_unset: return "filter_unset";
        case NetworkDelayStatus::filter_configured: return "filter_configured";
        case NetworkDelayStatus::unknown: return "unknown";
    }
    return "unknown";
}

class Controller {
public:
    Controller(uint32_t pid, const std::filesystem::path& directory) : pid_(pid), directory_(directory) {
        for (int version = 0; version < 2; ++version) {
            const auto source = path(version);
            std::ifstream in(source);
            if (!in) {
                if (std::filesystem::exists(source)) throw std::runtime_error("cannot read saved settings");
                continue;
            }
            std::string header, line;
            if (!std::getline(in, header) || (header != "OpenDrip settings 1" && header != "OpenDrip settings 2"))
                throw std::runtime_error("invalid saved settings header");
            size_t count = 0;
            while (std::getline(in, line)) {
                const auto equal = line.find('=');
                const auto* field = equal == std::string::npos ? nullptr : definition(line.substr(0, equal));
                double value;
                std::string extra;
                std::istringstream number(equal == std::string::npos ? "" : line.substr(equal + 1));
                number.imbue(std::locale::classic());
                if (++count > definitions.size() || !field || !supported(*field, version) ||
                    !(number >> value) || (number >> extra) || !valid(*field, value) ||
                    !valid(*field, canonical(*field, value)) ||
                    !saved_[version].values.emplace(static_cast<uint32_t>(field->field), canonical(*field, value)).second)
                    throw std::runtime_error("invalid saved setting");
            }
            if (in.bad()) throw std::runtime_error("cannot read saved settings");
            // Older panels saved their Background checkbox as hud.effects.
            auto& values = saved_[version].values;
            const auto effects = values.find(static_cast<uint32_t>(Field::effects));
            if (effects != values.end()) {
                values.try_emplace(static_cast<uint32_t>(Field::rounded), effects->second);
            }
        }
    }

    void select(uint32_t pid) {
        if (pid_ == pid) return;
        pid_ = pid;
        connected_ = false;
        current_ = {};
        clear_acknowledgements();
    }
    void select_version(int version) { if (!connected_) selected_ = version; }

    std::optional<std::string> chat(uint32_t pid, uint64_t session, std::string_view message) const {
        if (!pid || pid != pid_ || !session) return std::nullopt;
        auto command = "CHAT 1 " + std::to_string(session) + '\n';
        command.append(message);
        return request_text(pid_, command);
    }

    void refresh() {
        observe();
        apply_saved();
    }

    bool matches(uint32_t pid, uint64_t session, int version) {
        if (pid != pid_) return false;
        observe();
        const auto& state = current_.reply.state;
        return connected_ ? session == state.session && version == state.version : session == 0;
    }

private:
    void observe() {
        auto protocol = field_protocol;
        auto reply = request_fields(pid_, "FIELDS " + std::to_string(protocol) + '\n');
        while (protocol > 1 && reply && reply->reply.status == OPENDRIP_INVALID_ARGUMENT) {
            reply = request_fields(pid_, "FIELDS " + std::to_string(--protocol) + '\n');
        }
        connected_ = reply && reply->reply.status == OPENDRIP_OK && reply->reply.state.version >= 0 && reply->reply.state.version < 2;
        if (!connected_) return;
        const auto& observed = current_.reply.state;
        const auto& next = reply->reply.state;
        if (observed.session != next.session || observed.version != next.version) {
            clear_acknowledgements();
        }
        selected_ = next.version;
        current_ = *reply;
    }

    void apply_saved() {
        // Explicit module-off still wins. Install replacements before retiring
        // old components, then apply any explicit module-on requests last.
        for (int phase = 0; phase < 4 && connected_; ++phase) {
            for (const auto& [id, value] : saved_[selected_].values) {
                const auto& field = definitions[id];
                const int order = activation(field) ? (value ? 3 : 0) :
                                  (!value && component_switch(field.field) ? 2 : 1);
                if (order != phase || !available(id) || acknowledged_.count(id)) continue;
                const auto failed = failed_revision_.find(id);
                if (failed != failed_revision_.end() && failed->second == current_.reply.state.revision) continue;
                apply(id, value);
                if (!connected_) break;
            }
        }
    }

public:
    bool save(int version, const std::map<uint32_t, double>& changes) {
        auto next = saved_[version].values;
        for (const auto& [id, value] : changes) next[id] = value;
        const auto destination = path(version);
        std::filesystem::create_directories(directory_);
        auto temporary = destination;
        temporary += L".tmp." + std::to_wstring(GetCurrentProcessId());
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.imbue(std::locale::classic());
        out << "OpenDrip settings 2\n" << std::setprecision(std::numeric_limits<double>::max_digits10);
        for (const auto& [id, setting] : next) out << definitions[id].id << '=' << setting << '\n';
        out.close();
        if (!out || !MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            return false;
        }
        saved_[version].values = std::move(next);
        if (!connected_) selected_ = version;
        if (version == current_.reply.state.version) {
            for (const auto& change : changes) acknowledged_.erase(change.first);
            failed_revision_.clear();
        }
        apply_saved();
        return true;
    }

    std::string json() const {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::boolalpha << std::setprecision(std::numeric_limits<double>::max_digits10);
        const auto& saved = saved_[selected_].values;
        const auto& state = current_.reply.state;
        const auto network_delay = connected_ ? current_.network_delay : NetworkDelayStatus::unknown;
        const auto host = connected_ ? current_.host : HostInfo{};
        const int selector = host.profile.selector;
        const auto label = selector && selector != 15 && selector != 54
            ? "Drip #" + std::to_string(selector) : std::string(version_name(selected_));
        const auto source = host.source == SelectionSource::signature ? "signature" :
                            host.source == SelectionSource::shared ? "shared" :
                            host.source == SelectionSource::requested ? "requested" : "unknown";
        bool applied = connected_ && !saved.empty();
        for (const auto& [id, value] : saved) applied &= field_applied(id, value);
        out << "{\"application\":\"OpenDrip\",\"connected\":" << connected_ << ",\"pid\":" << pid_
            << ",\"console_pid\":" << GetCurrentProcessId() << ",\"version\":" << selected_
            << ",\"version_name\":\"" << label << "\",\"host_selection\":" << selector
            << ",\"host_mapping\":\"" << (selector ? host_mapping_name(host.profile.mapping) : "unknown")
            << "\",\"host_selection_source\":\"" << source << "\",\"session\":\"" << (connected_ ? state.session : 0)
            << "\",\"revision\":\"" << (connected_ ? state.revision : 0)
            << "\",\"network_delay\":\"" << network_delay_name(network_delay) << "\",\"saved\":" << !saved.empty()
            << ",\"applied\":" << applied << ",\"desired\":";
        write_value(out, definitions[index(Field::fps)], desired(static_cast<uint32_t>(Field::fps)));
        out << ",\"fields\":[";
        for (size_t id = 0; id < definitions.size(); ++id) {
            const auto& field = definitions[id];
            if (id) out << ',';
            out << "{\"id\":\"" << field.id << "\",\"label\":\"" << field.label << "\",\"module\":\"" << field.module
                << "\",\"category\":\"" << field.category << "\",\"ordinal\":" << field.ordinal
                << ",\"type\":\"" << (field.type == FieldType::boolean ? "boolean" : field.type == FieldType::integer ? "integer" : "number")
                << "\",\"unit\":\"" << field.unit << "\",\"versions\":[" << (field.versions == 3 ? "0,1" : field.versions == 1 ? "0" : "1")
                << "],\"supported\":" << available(id) << ",\"range_known\":" << (field.bounded || field.type == FieldType::boolean)
                << ",\"default_known\":false,\"original_range_known\":false,\"positive\":" << field.positive << ",\"value\":";
            write_value(out, field, actual(static_cast<uint32_t>(id)));
            const auto wanted = desired(static_cast<uint32_t>(id));
            out << ",\"desired\":"; write_value(out, field, wanted);
            out << ",\"saved\":" << wanted.has_value() << ",\"applied\":" << (wanted && field_applied(static_cast<uint32_t>(id), *wanted))
                << ",\"rejected\":" << (connected_ && wanted && failed_revision_.count(static_cast<uint32_t>(id)) != 0);
            if (field.bounded) out << ",\"minimum\":" << field.minimum << ",\"maximum\":" << field.maximum;
            out << ",\"step\":" << field.step << '}';
        }
        const auto& h = state.hud;
        out << "],\"hud\":{\"enabled\":" << bool(state.hud_enabled) << ",\"scale\":" << h.scale << ",\"red\":" << h.accent_red
            << ",\"green\":" << h.accent_green << ",\"blue\":" << h.accent_blue << ",\"mode\":" << h.mode
            << ",\"notices\":" << bool(h.show_notices) << ",\"rounded\":" << bool(h.rounded)
            << ",\"effects\":" << bool(h.effects) << ",\"lowercase\":" << bool(h.lowercase_notices) << "}}";
        return out.str();
    }

private:
    static const char* version_name(int version) { return version == 0 ? "1.8.9" : "1.21.4"; }
    std::filesystem::path path(int version) const { return directory_ / (std::string(version_name(version)) + ".settings"); }
    void clear_acknowledgements() { acknowledged_.clear(); failed_revision_.clear(); }
    std::optional<double> desired(uint32_t id) const {
        const auto found = saved_[selected_].values.find(id);
        return found == saved_[selected_].values.end() ? std::nullopt : std::optional(found->second);
    }
    std::optional<double> actual(uint32_t id) const {
        if (!connected_ || id >= current_.values.size() || !current_.values[id].known) return std::nullopt;
        return current_.values[id].value;
    }
    bool available(size_t id) const {
        return supported(definitions[id], selected_) && (!connected_ || id < current_.values.size());
    }
    bool field_applied(uint32_t id, double value) const {
        return connected_ && acknowledged_.count(id) && actual(id) == std::optional(value);
    }
    static void write_value(std::ostream& out, const Definition& field, std::optional<double> value) {
        if (!value) out << "null";
        else if (field.type == FieldType::boolean) out << bool(*value);
        else out << *value;
    }
    void apply(uint32_t id, double value) {
        std::ostringstream command;
        command.imbue(std::locale::classic());
        const auto session = current_.reply.state.session;
        const auto protocol = current_.protocol;
        command << std::setprecision(std::numeric_limits<double>::max_digits10)
                << "SET " << protocol << ' ' << selected_ << ' ' << session << ' ' << id << ' ' << value << '\n';
        const auto reply = request_fields(pid_, command.str());
        if (!reply || reply->protocol != protocol || reply->reply.state.session != session ||
            reply->reply.state.version != selected_) {
            connected_ = false;
            return;
        }
        current_ = *reply;
        if (reply->reply.status == OPENDRIP_OK && actual(id) == std::optional(value)) {
            acknowledged_[id] = value; failed_revision_.erase(id);
        } else failed_revision_[id] = current_.reply.state.revision;
    }

    uint32_t pid_;
    std::filesystem::path directory_;
    std::array<SavedFields, 2> saved_{};
    int selected_ = 0;
    bool connected_ = false;
    std::map<uint32_t, double> acknowledged_;
    std::map<uint32_t, uint64_t> failed_revision_;
    FieldsReply current_{};
};

}
