#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace opendrip {

class HudPanelOutbox;
class HudPanelRecords;

inline constexpr std::size_t hud_panel_message_limit = 127;
std::string_view trim_hud_panel_message(std::string_view text) noexcept;
bool valid_hud_panel_message(std::string_view text) noexcept;

enum class HudPanelSubmitResult { empty, queued, full, dropped };

class HudPanelComposer {
public:
    explicit HudPanelComposer(bool byte_input = false) noexcept : byte_input_(byte_input) {}
    void open() noexcept;
    bool insert(std::string_view text, bool paste);
    void edit(uint32_t win_key, bool shift, bool control);
    HudPanelSubmitResult submit(HudPanelOutbox& outbox);
    void submit_local(HudPanelRecords& records);
    void collapse_selection() noexcept { anchor_ = cursor_; }
    std::string_view selected_text() const noexcept;
    void erase_selection() noexcept;
    std::string_view draft() const noexcept;
    std::size_t cursor() const noexcept;
    std::size_t anchor() const noexcept;

private:
    bool insert_bytes(std::string_view text, bool paste) noexcept;
    void replace(std::size_t first, std::size_t last, std::string_view text) noexcept;
    std::size_t previous(std::size_t offset) const noexcept;
    std::size_t next(std::size_t offset) const noexcept;
    std::size_t word_left(bool whitespace) const noexcept;
    std::size_t word_right() const noexcept;
    void move_cursor(std::size_t offset, bool extend) noexcept;
    void erase(std::size_t first, std::size_t last) noexcept;
    void browse(bool older) noexcept;
    void remember(std::string text) noexcept;

    bool byte_input_;
    std::array<char, hud_panel_message_limit + 1> draft_{};
    std::size_t size_ = 0;
    std::size_t cursor_ = 0;
    std::size_t anchor_ = 0;
    std::array<std::string, 24> history_;
    std::size_t history_next_ = 0;
    std::size_t history_size_ = 0;
    std::size_t history_depth_ = 0;
};

}
