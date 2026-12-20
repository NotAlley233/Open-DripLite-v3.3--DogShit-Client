#include "notifications.hpp"

#include "../shared/legacy_crt_ctype.hpp"
#include "../shared/msvcrt_vsprintf.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>

namespace opendrip {
namespace {

constexpr uint64_t notice_countdown_ms = 2500;
constexpr uint32_t module_notice_kind = 0x78c8bfde;

std::string copy_notice_text(const char* text, bool lowercase) {
    std::string value(text);
    if (lowercase) {
        static const auto to_lower = legacy_crt_ctype("tolower");
        if (const auto convert = to_lower) {
            // The captured queue passes sign-extended ANSI bytes to msvcrt!tolower.
            for (auto& ch : value) {
                ch = static_cast<char>(convert(static_cast<signed char>(ch)));
            }
        } else {
            for (auto& ch : value) {
                if (ch >= 'A' && ch <= 'Z') {
                    ch = static_cast<char>(ch - 'A' + 'a');
                }
            }
        }
    }
    return value;
}

}

void HudNoticeQueue::push(const OpenDripHudNoticeEventV1& event, HudNoticeClock clock) {
    Entry entry{};
    if (event.title) {
        entry.title = std::make_shared<const std::string>(copy_notice_text(event.title, event.lowercase != 0));
    }
    if (event.message) {
        entry.message = std::make_shared<const std::string>(copy_notice_text(event.message, event.lowercase != 0));
    }
    entry.state.glyph = event.title ? static_cast<uint8_t>(' ') : event.glyph;
    entry.state.kind = event.kind;
    const uint64_t now_ms = clock();
    entry.state.animation_started_ms = now_ms;
    entry.state.countdown_started_ms = now_ms + notice_transition_ms;
    entry.state.duration_ms = notice_countdown_ms;
    entries_.push_back(std::move(entry));
}

void HudNoticeQueue::push_roster_change(std::string_view name, bool added, bool lowercase, HudNoticeClock clock) {
    char body[128]{};
    const std::string player_name(name);
    const char* pattern = added ? "%s has been added to your friends list" :
                                  "%s has been removed from your friends list";
    legacy_format(body, pattern, player_name.c_str());
    const auto kind = added ? 0x3472a2e5U : 0x074a79e4U;
    const OpenDripHudNoticeEventV1 event{sizeof(event), "Friends", body, kind, ' ', lowercase};
    push(event, clock);
}

void HudNoticeQueue::set_status(const OpenDripHudStatusV1* status) {
    if (!status) {
        status_.reset();
        return;
    }
    StatusSource pending{status->state, {}};
    const std::array messages{status->initial_message, status->red_message, status->yellow_message,
                              status->accent_message};
    for (size_t index = 0; index < messages.size(); ++index) {
        if (messages[index]) {
            pending.messages[index].emplace(messages[index]);
        }
    }
    status_ = std::move(pending);
}

void HudNoticeQueue::flush_status(HudNoticeClock clock, bool lowercase) {
    if (!status_) {
        return;
    }
    constexpr std::array<uint32_t, 4> kinds{0x3472a2e5, 0x074a79e4, 0x19b0e80d, module_notice_kind};
    constexpr std::array<uint8_t, 4> glyphs{'.', ':', ':', ','};
    const uint32_t state = status_->state;
    if (state <= kinds.size() && (state >= 2 || !initial_sent_)) {
        const size_t index = state == 0 ? 0 : state - 1;
        const auto& message = status_->messages[index];
        if (message || state == 0) {
            const OpenDripHudNoticeEventV1 event{sizeof(event), nullptr, message ? message->c_str() : nullptr,
                                                kinds[index], glyphs[index], lowercase};
            push(event, clock);
        }
        if (state <= 1) {
            initial_sent_ = true;
        }
    }
    status_->state = 0;
}

void HudNoticeQueue::flush_pending(HudNoticeClock clock, bool lowercase) {
    flush_status(clock, lowercase);
    flush_module_changes(clock, lowercase);
}

void HudNoticeQueue::collect_module_change(const char* name, bool enabled, bool lowercase) {
    auto& changes = enabled ? enabled_changes_ : disabled_changes_;
    if (changes.count == std::numeric_limits<size_t>::max()) {
        throw std::length_error("too many pending HUD module changes");
    }
    if (changes.count == 0) {
        changes.first_name = copy_notice_text(name, lowercase);
    } else if (changes.count == 1) {
        changes.first_name.reset();
    }
    ++changes.count;
}

void HudNoticeQueue::flush_module_changes(HudNoticeClock clock, bool lowercase) {
    const auto flush = [&](ModuleChanges& changes, const char* singular, const char* plural_pattern) {
        if (changes.count == 0) {
            return;
        }
        const char* title = nullptr;
        char plural[128]{};
        const char* message = singular;
        if (changes.first_name) {
            title = changes.first_name->c_str();
        } else {
            legacy_format(plural, plural_pattern, static_cast<std::int32_t>(changes.count));
            message = plural;
        }
        const OpenDripHudNoticeEventV1 event{sizeof(event), title, message, module_notice_kind,
                                            static_cast<uint8_t>(' '), lowercase};
        push(event, clock);
        changes = {};
    };

    flush(enabled_changes_, "Module has been enabled", "%d mods have been enabled");
    flush(disabled_changes_, "Module has been disabled", "%d mods have been disabled");
}

void HudNoticeQueue::prune(HudNoticeClock clock) {
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [clock](const Entry& entry) {
        return notice_removed(entry.state, clock());
    }), entries_.end());
}

void HudNoticeQueue::write_animation(size_t index, const OpenDripHudNotice& state) noexcept {
    entries_[index].state.animation_started_ms = state.animation_started_ms;
    entries_[index].state.expiring = state.expiring;
}

}
