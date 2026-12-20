#include "chat_panel_composer.hpp"
#include "chat_panel_outbox.hpp"
#include "chat_panel_records.hpp"
#include "../shared/legacy_crt_ctype.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace opendrip {

namespace {

bool continuation(unsigned char byte) noexcept {
    return (byte & 0xc0U) == 0x80U;
}

bool control_byte(unsigned char byte) noexcept {
    return byte < 0x20U || byte == 0x7fU;
}

bool printable_byte(unsigned char byte) noexcept {
    static const auto is_alnum = legacy_crt_ctype("isalnum");
    return (byte >= 0x20U && byte <= 0x7eU) || (is_alnum && is_alnum(byte) != 0);
}

bool word_separator(unsigned char byte, bool whitespace) noexcept {
    if (!whitespace) {
        return byte == ' ';
    }
    static const auto is_space = legacy_crt_ctype("isspace");
    return is_space ? is_space(byte) != 0 : (byte == ' ' || (byte >= '\t' && byte <= '\r'));
}

// Validate the whole input before selecting a prefix that fits the draft.
std::size_t utf8_prefix(std::string_view text, std::size_t limit, bool paste) noexcept {
    std::size_t prefix = 0;
    for (std::size_t offset = 0; offset < text.size();) {
        const auto lead = static_cast<unsigned char>(text[offset]);
        std::size_t length = 1;
        if (lead > 0x7fU) {
            if (lead < 0xc2U || lead > 0xf4U) {
                return std::string_view::npos;
            }
            length = lead < 0xe0U ? 2U : lead < 0xf0U ? 3U : 4U;
            if (length > text.size() - offset) {
                return std::string_view::npos;
            }

            const auto second = static_cast<unsigned char>(text[offset + 1]);
            if ((lead == 0xe0U && second < 0xa0U) || (lead == 0xedU && second >= 0xa0U) ||
                (lead == 0xf0U && second < 0x90U) || (lead == 0xf4U && second >= 0x90U)) {
                return std::string_view::npos;
            }
            for (std::size_t i = 1; i < length; ++i) {
                if (!continuation(static_cast<unsigned char>(text[offset + i]))) {
                    return std::string_view::npos;
                }
            }
        } else if (!paste && control_byte(lead)) {
            return std::string_view::npos;
        }

        offset += length;
        if (offset <= limit) {
            prefix = offset;
        }
    }
    return prefix;
}

}

void HudPanelComposer::open() noexcept {
    draft_.fill('\0');
    size_ = cursor_ = anchor_ = 0;
}

bool HudPanelComposer::insert(std::string_view text, bool paste) {
    if (text.empty()) {
        if (!paste) {
            return false;
        }
        erase_selection();
        return true;
    }
    if (byte_input_) {
        return insert_bytes(text, paste);
    }
    if (text.size() > (paste ? 1024U : draft_.size() - 2)) {
        return false;
    }

    const auto first = std::min(cursor_, anchor_);
    const auto last = std::max(cursor_, anchor_);
    const auto retained = size_ - (last - first);
    const auto limit = draft_.size() - (paste ? 1U : 2U);
    if (retained >= limit) {
        return false;
    }
    const auto count = utf8_prefix(text, limit - retained, paste);
    if (!count || count == std::string_view::npos || (!paste && count != text.size())) {
        return false;
    }

    std::array<char, 127> input;
    for (std::size_t i = 0; i < count; ++i) {
        input[i] = control_byte(static_cast<unsigned char>(text[i])) ? '?' : text[i];
    }
    replace(first, last, {input.data(), count});
    return true;
}

bool HudPanelComposer::insert_bytes(std::string_view text, bool paste) noexcept {
    if (paste) {
        if (text.size() > 1024) {
            return false;
        }
        const auto first = std::min(cursor_, anchor_);
        const auto last = std::max(cursor_, anchor_);
        const auto count = std::min(text.size(), draft_.size() - 1 - (size_ - (last - first)));
        std::array<char, 127> input;
        for (std::size_t i = 0; i < count; ++i) {
            input[i] = printable_byte(static_cast<unsigned char>(text[i])) ? text[i] : '?';
        }
        replace(first, last, {input.data(), count});
        return true;
    }

    const auto limit = draft_.size() - 2;
    if (text.size() > limit || !std::all_of(text.begin(), text.end(), printable_byte)) {
        return false;
    }
    for (const char byte : text) {
        if (size_ >= limit) {
            collapse_selection();
            break;
        }
        const auto first = std::min(cursor_, anchor_);
        const auto last = std::max(cursor_, anchor_);
        const auto retained = size_ - (last - first);
        const auto suffix = retained - first;
        // On ERANGE, the Windows CRT leaves the suffix in place and the character overwrites its first byte.
        const auto replace_end = suffix > limit - retained ? last + 1 : last;
        replace(first, replace_end, {&byte, 1});
    }
    return true;
}

void HudPanelComposer::replace(std::size_t first, std::size_t last, std::string_view text) noexcept {
    std::memmove(draft_.data() + first + text.size(), draft_.data() + last, size_ - last + 1);
    if (!text.empty()) {
        std::memcpy(draft_.data() + first, text.data(), text.size());
    }
    size_ = size_ - (last - first) + text.size();
    move_cursor(first + text.size(), false);
}

std::size_t HudPanelComposer::previous(std::size_t offset) const noexcept {
    if (offset) {
        --offset;
        while (!byte_input_ && offset && continuation(static_cast<unsigned char>(draft_[offset]))) {
            --offset;
        }
    }
    return offset;
}

std::size_t HudPanelComposer::next(std::size_t offset) const noexcept {
    if (offset < size_) {
        ++offset;
        while (!byte_input_ && offset < size_ && continuation(static_cast<unsigned char>(draft_[offset]))) {
            ++offset;
        }
    }
    return offset;
}

std::size_t HudPanelComposer::word_left(bool whitespace) const noexcept {
    auto offset = cursor_;
    while (offset && word_separator(static_cast<unsigned char>(draft_[offset - 1]), whitespace)) {
        --offset;
    }
    while (offset && !word_separator(static_cast<unsigned char>(draft_[offset - 1]), whitespace)) {
        offset = previous(offset);
    }
    return offset;
}

std::size_t HudPanelComposer::word_right() const noexcept {
    auto offset = cursor_;
    while (offset < size_ && draft_[offset] != ' ') {
        offset = next(offset);
    }
    while (offset < size_ && draft_[offset] == ' ') {
        ++offset;
    }
    return offset;
}

void HudPanelComposer::move_cursor(std::size_t offset, bool extend) noexcept {
    cursor_ = offset;
    if (!extend) {
        anchor_ = offset;
    }
}

void HudPanelComposer::erase(std::size_t first, std::size_t last) noexcept {
    replace(first, last, {});
}

void HudPanelComposer::browse(bool older) noexcept {
    if (!history_size_) {
        return;
    }
    if (older) {
        history_depth_ = std::min(history_depth_ + 1, history_size_);
    } else if (history_depth_) {
        --history_depth_;
    }
    if (history_depth_) {
        const auto index = (history_next_ + history_.size() - history_depth_) % history_.size();
        const auto& entry = history_[index];
        // The byte editor's native recall copy has room for 126 bytes and a NUL.
        const auto limit = draft_.size() - (byte_input_ ? 2 : 1);
        size_ = std::min(entry.size(), limit);
        std::copy_n(entry.data(), size_, draft_.data());
        draft_[size_] = '\0';
    } else {
        size_ = 0;
        draft_[0] = '\0';
    }
    move_cursor(size_, false);
}

void HudPanelComposer::edit(uint32_t win_key, bool shift, bool control) {
    switch (win_key) {
        case 0x08: // Backspace
            if (cursor_ != anchor_) {
                erase_selection();
            } else {
                erase(control ? word_left(byte_input_) : previous(cursor_), cursor_);
            }
            break;
        case 0x23: // End
            move_cursor(size_, shift);
            break;
        case 0x24: // Home
            move_cursor(0, shift);
            break;
        case 0x25: // Left
            move_cursor(control ? word_left(false) : previous(cursor_), shift);
            break;
        case 0x26: // Up
            browse(true);
            break;
        case 0x27: // Right
            move_cursor(control ? word_right() : next(cursor_), shift);
            break;
        case 0x28: // Down
            browse(false);
            break;
        case 0x2e: { // Delete
            if (cursor_ != anchor_) {
                erase_selection();
                break;
            }
            auto end = next(cursor_);
            if (control) {
                end = cursor_;
                while (end < size_ && word_separator(static_cast<unsigned char>(draft_[end]), byte_input_)) {
                    ++end;
                }
                while (end < size_ && !word_separator(static_cast<unsigned char>(draft_[end]), byte_input_)) {
                    end = next(end);
                }
            }
            erase(cursor_, end);
            break;
        }
        case 0x41: // A
            if (control) {
                anchor_ = 0;
                cursor_ = size_;
            }
            break;
    }
}

std::string_view trim_hud_panel_message(std::string_view text) noexcept {
    constexpr std::string_view spaces = " \t\n\v\f\r";
    const auto first = text.find_first_not_of(spaces);
    return first == std::string_view::npos ? std::string_view{} :
        text.substr(first, text.find_last_not_of(spaces) - first + 1);
}

bool valid_hud_panel_message(std::string_view text) noexcept {
    return !text.empty() && utf8_prefix(text, hud_panel_message_limit, false) == text.size();
}

HudPanelSubmitResult HudPanelComposer::submit(HudPanelOutbox& outbox) {
    const auto message = trim_hud_panel_message(draft());
    if (message.empty()) {
        if (byte_input_ || outbox.native_mode) {
            collapse_selection();
        }
        return HudPanelSubmitResult::empty;
    }
    const bool full = outbox.full();
    if (full && !outbox.native_mode) {
        return HudPanelSubmitResult::full;
    }
    // Prepare the history entry before publishing. Moving it into place cannot fail.
    std::string recalled(draft());
    outbox.submit(message);
    remember(std::move(recalled));
    return full ? HudPanelSubmitResult::dropped : HudPanelSubmitResult::queued;
}

void HudPanelComposer::submit_local(HudPanelRecords& records) {
    const auto message = trim_hud_panel_message(draft());
    if (message.empty()) return;
    std::string recalled(draft());
    records.post({-1, 0, 5, 1, "Game", std::string(message)});
    remember(std::move(recalled));
}

void HudPanelComposer::remember(std::string text) noexcept {
    history_[history_next_] = std::move(text);
    history_next_ = (history_next_ + 1) % history_.size();
    history_size_ = std::min(history_size_ + 1, history_.size());
    history_depth_ = 0;
    open();
}

std::string_view HudPanelComposer::selected_text() const noexcept {
    const auto first = std::min(cursor_, anchor_);
    return draft().substr(first, std::max(cursor_, anchor_) - first);
}

void HudPanelComposer::erase_selection() noexcept {
    erase(std::min(cursor_, anchor_), std::max(cursor_, anchor_));
}

std::string_view HudPanelComposer::draft() const noexcept {
    return {draft_.data(), size_};
}

std::size_t HudPanelComposer::cursor() const noexcept {
    return cursor_;
}

std::size_t HudPanelComposer::anchor() const noexcept {
    return anchor_;
}

}
