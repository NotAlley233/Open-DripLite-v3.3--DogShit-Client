#include "modules/visual/chat_panel_composer.hpp"
#include "modules/visual/chat_panel_outbox.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <clocale>
#include <iostream>
#include <stdexcept>

namespace {

using opendrip::HudPanelComposer;
using opendrip::HudPanelOutbox;
using opendrip::HudPanelSlotTag;
using opendrip::HudPanelSubmitResult;

constexpr std::string_view e_acute = "\xc3\xa9";
constexpr std::string_view smile = "\xf0\x9f\x99\x82";
constexpr std::string_view unicode_draft = "\xc3\xa9\xe7\x8c\xab\xf0\x9f\x99\x82";

void require(bool condition, const char* context) {
    if (!condition) {
        throw std::runtime_error(context);
    }
}

void check_edits() {
    HudPanelComposer editor;
    require(editor.insert("foo  bar baz", false), "insert initial words");
    editor.edit(0x25, false, true);  // Ctrl+Left
    require(editor.cursor() == 9 && editor.anchor() == 9, "move back by a word");
    editor.edit(0x24, true, false);  // Shift+Home
    require(editor.selected_text() == "foo  bar ", "extend backwards to start");
    editor.erase_selection();
    require(editor.draft() == "baz" && editor.cursor() == 0 && editor.anchor() == 0, "cut reversed selection");
    editor.edit(0x27, true, true);  // Ctrl+Shift+Right
    require(editor.selected_text() == "baz", "extend forward by a word");
    require(editor.insert("pre baz", false), "replace selected word");
    editor.edit(0x24, false, false);  // Home
    editor.edit(0x27, false, true);   // Ctrl+Right
    editor.edit(0x2e, false, true);   // Ctrl+Delete
    require(editor.draft() == "pre " && editor.cursor() == 4, "delete next word");
    editor.edit(0x08, false, true);   // Ctrl+Backspace
    require(editor.draft().empty(), "delete previous word and intervening space");

    require(editor.insert(unicode_draft, false), "insert full UTF-8 code points");
    editor.edit(0x25, true, false);  // Shift+Left
    require(editor.selected_text() == smile && editor.cursor() == 5, "select one four-byte code point");
    editor.edit(0x08, false, false);  // Backspace
    editor.edit(0x25, false, false);  // Left
    editor.edit(0x2e, false, false);  // Delete
    require(editor.draft() == e_acute && editor.cursor() == 2 && editor.anchor() == 2, "erase whole code points");
    editor.edit(0x41, false, true);   // Ctrl+A
    require(editor.anchor() == 0 && editor.selected_text() == e_acute, "select all UTF-8 text");
    require(editor.insert(editor.selected_text(), true), "replace selection with text from its own view");
    editor.edit(0x23, false, false);  // End
    require(editor.cursor() == 2 && editor.anchor() == 2, "collapse at end");
}

void check_input_limits() {
    HudPanelComposer editor;
    require(editor.insert(std::string(126, 'x'), false), "accept 126 typed bytes");
    require(!editor.insert("y", false) && editor.draft().size() == 126, "reject typed byte 127");
    require(editor.insert("y", true) && editor.draft().size() == 127, "paste byte 127");
    editor.edit(0x41, false, true);
    require(!editor.insert(std::string(1025, 'z'), true), "reject oversized paste source");
    require(editor.selected_text().size() == 127, "rejected paste preserves selection");
    require(editor.insert(std::string(1024, 'z'), true) && editor.draft() == std::string(127, 'z'), "limit paste prefix");

    editor.open();
    require(editor.insert(std::string(125, 'x'), false), "prepare boundary for UTF-8 paste");
    require(!editor.insert("\xe7\x8c\xabZ", true) && editor.draft().size() == 125, "avoid splitting an oversize code point");
    require(!editor.insert("ab\xed\xa0\x80", true), "validate even the excluded suffix");
    require(editor.insert("\xc3\xa9\xf0\x9f\x99\x82", true) && editor.draft().substr(125) == e_acute, "keep complete prefix");

    for (const std::string_view malformed : {"\x80", "\xc0\xaf", "\xe0\x80\x80", "\xe2\x82", "\xed\xa0\x80",
                                             "\xf0\x80\x80\x80", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80"}) {
        editor.open();
        require(!editor.insert(malformed, true) && !editor.insert(malformed, false), "reject malformed UTF-8");
    }
    require(!editor.insert("a\tb", false), "ignore control bytes in typed text");
    require(editor.insert("a\tb\nc\x7f", true) && editor.draft() == "a?b?c?", "sanitize pasted control bytes");
}

void check_empty_paste() {
    HudPanelComposer editor;
    for (const bool reversed : {false, true}) {
        editor.open();
        require(editor.insert(unicode_draft, false), "prepare UTF-8 draft for empty paste");
        require(editor.insert({}, true) && editor.draft() == unicode_draft && editor.cursor() == unicode_draft.size(),
                "empty paste without a selection keeps the draft");
        editor.edit(0x24, false, false);  // Home
        editor.edit(0x27, false, false);  // Right
        if (reversed) {
            editor.edit(0x27, false, false);
        }
        editor.edit(reversed ? 0x25 : 0x27, true, false);
        require(!editor.insert({}, false) && editor.selected_text() == "\xe7\x8c\xab", "empty typing keeps selection");
        require(editor.insert({}, true) && editor.draft() == std::string(e_acute) + std::string(smile) &&
                editor.cursor() == e_acute.size() && editor.anchor() == e_acute.size(),
                "empty paste removes a complete selected code point");
    }
}

void check_submissions() {
    HudPanelComposer editor;
    HudPanelOutbox outbox;
    const auto text = [&] {
        const auto* event = outbox.front();
        return event ? std::string_view(event->text) : std::string_view{};
    };
    require(editor.insert("  ", false) && editor.submit(outbox) == HudPanelSubmitResult::empty && editor.draft() == "  ",
            "retain blank draft");
    require(editor.insert("  first  ", false) && editor.submit(outbox) == HudPanelSubmitResult::queued, "submit padded text");
    require(editor.draft().empty() && text() == "first", "clear draft and enqueue trimmed text");
    editor.open();
    editor.edit(0x26, false, false);  // Up
    require(editor.draft() == "    first  " && text() == "first", "recall untrimmed draft after open");
    editor.edit(0x28, false, false);  // Down
    require(editor.draft().empty(), "return to fresh draft");
    outbox.pop();

    for (int i = 1; i <= 63; ++i) {
        require(editor.insert(std::to_string(i), false) && editor.submit(outbox) == HudPanelSubmitResult::queued,
                "fill outbound FIFO");
    }
    require(editor.submit(outbox) == HudPanelSubmitResult::empty, "empty input with full FIFO");
    require(editor.insert("  ", false), "prepare blank draft while FIFO is full");
    editor.edit(0x41, false, true);
    require(editor.submit(outbox) == HudPanelSubmitResult::empty && editor.selected_text() == "  " &&
            text() == "1", "blank input with full FIFO retains draft and selection");
    require(editor.insert("retry", false), "prepare draft while FIFO is full");
    editor.edit(0x41, false, true);
    require(editor.submit(outbox) == HudPanelSubmitResult::full && editor.selected_text() == "retry" && text() == "1",
            "retain draft and ordering on full FIFO");
    outbox.pop();
    require(editor.submit(outbox) == HudPanelSubmitResult::queued, "retry when room is available");
    for (int i = 2; i <= 63; ++i) {
        require(text() == std::to_string(i), "consume FIFO in submission order");
        outbox.pop();
    }
    require(text() == "retry", "read retried draft after wraparound");
    outbox.pop();
    outbox.pop();
    require(!outbox.front(), "consume empty FIFO safely");

    editor.edit(0x26, false, false);
    require(editor.draft() == "retry", "recall latest submission");
    for (int i = 63; i >= 41; --i) {
        editor.edit(0x26, false, false);
        require(editor.draft() == std::to_string(i), "recall history in reverse submission order");
    }
    editor.edit(0x26, false, false);
    require(editor.draft() == "41", "cap retained history at 24 drafts");
}

void check_byte_input() {
    HudPanelComposer editor(true);
    require(editor.insert("abcd", false), "type raw ASCII bytes");
    editor.edit(0x25, false, false);
    editor.edit(0x25, true, false);
    require(editor.insert("Q", false) && editor.draft() == "abQd" && editor.anchor() == 3,
            "replace a reversed byte selection");
    require(!editor.insert(e_acute, false) && editor.draft() == "abQd", "reject non-printable typed bytes in C locale");
    editor.edit(0x41, false, true);
    require(editor.insert(" A!\x1f\x7e\x7f\x80\xff\t\r\n9", true) && editor.draft() == " A!?~??????9",
            "filter pasted bytes individually");
    editor.edit(0x41, false, true);
    require(!editor.insert(std::string(1025, 'z'), true) && editor.selected_text() == " A!?~??????9",
            "oversized paste keeps the selection");
    require(editor.insert("", true) && editor.draft().empty(), "empty byte paste deletes the selection");
    require(editor.insert(std::string(126, 'a'), false), "type up to the native limit");
    editor.edit(0x41, false, true);
    require(editor.insert("!", false) && editor.draft() == std::string(126, 'a') && editor.selected_text().empty(),
            "whole-line limit precedes selection replacement");
    editor.edit(0x41, false, true);
    require(editor.insert(std::string(1024, 'b'), true) && editor.draft() == std::string(127, 'b'),
            "paste uses selection capacity and accepts source length 1024");
    editor.open();
    const std::string long_draft = "ABCDE" + std::string(120, 'a');
    require(editor.insert(long_draft, true), "prepare long line");
    editor.edit(0x24, false, false);
    require(editor.insert("!", false) && editor.draft() == "!" + long_draft.substr(1) &&
            editor.cursor() == 1 && editor.anchor() == 1,
            "overwrite the first byte when the suffix cannot shift");

    editor.open();
    require(editor.insert(long_draft, true), "prepare long line with selection");
    editor.edit(0x24, false, false);
    editor.edit(0x27, true, false);
    editor.edit(0x27, true, false);
    require(editor.insert("!", false) && editor.draft() == "!" + long_draft.substr(3) &&
            editor.cursor() == 1 && editor.anchor() == 1,
            "remove the selection before overwriting the first retained suffix byte");
}

void check_history_reopen() {
    HudPanelComposer editor;
    HudPanelOutbox outbox;
    for (const std::string_view text : {"first", "second", "third"}) {
        require(editor.insert(text, false) && editor.submit(outbox) == HudPanelSubmitResult::queued, "seed history");
    }
    editor.edit(0x26, false, false);  // Up
    require(editor.draft() == "third", "recall the latest draft");
    editor.open();
    require(editor.draft().empty() && editor.cursor() == 0 && editor.anchor() == 0, "reopen clears the draft and selection");
    editor.edit(0x26, false, false);
    require(editor.draft() == "second", "Up resumes at the retained history depth");
    editor.edit(0x26, false, false);
    require(editor.draft() == "first" && editor.insert(" edited", false), "edit the oldest draft");
    editor.edit(0x26, false, false);
    require(editor.draft() == "first" && editor.cursor() == 5 && editor.anchor() == 5, "Up reloads the oldest draft");

    editor.open();
    editor.edit(0x28, false, false);  // Down
    require(editor.draft() == "second", "Down resumes from the oldest depth after reopen");
    require(editor.insert(" revised", false) && editor.submit(outbox) == HudPanelSubmitResult::queued,
            "submit from a recalled draft");
    editor.edit(0x26, false, false);
    require(editor.draft() == "second revised", "successful submit resets history depth");
}

void check_legacy_byte_classification() {
    const auto crt = LoadLibraryExW(L"msvcrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    require(crt, "load Windows legacy CRT for the composer locale test");
    const auto address = GetProcAddress(crt, "setlocale");
    const auto set_locale = reinterpret_cast<decltype(&std::setlocale)>(reinterpret_cast<void*>(address));
    require(set_locale && set_locale(LC_CTYPE, "C"), "select the legacy CRT C locale");

    HudPanelComposer editor(true);
    constexpr std::string_view letters = "\xe9\xff";
    require(!editor.insert(letters, false), "C locale filters high bytes in typed input");
    require(editor.insert(letters, true) && editor.draft() == "??", "C locale sanitizes high bytes in pasted text");

    require(set_locale(LC_CTYPE, "English_United States.1252"), "select legacy code page 1252");
    editor.open();
    require(editor.insert(letters, false) && editor.draft() == letters &&
            editor.cursor() == 2 && editor.anchor() == 2, "type unsigned legacy CRT alphabetic bytes");
    editor.edit(0x41, false, true);
    require(editor.insert("\xe9\xff\x81", true) && editor.draft() == "\xe9\xff?" &&
            editor.cursor() == 3 && editor.anchor() == 3, "paste preserves legacy CRT alphabetic bytes");

    constexpr std::string_view words = "A\xa0" "B";
    const auto prepare_words = [&] {
        require(set_locale(LC_CTYPE, "English_United States.437"), "select legacy code page 437");
        editor.open();
        require(editor.insert(words, true) && editor.draft() == words, "paste the code page 437 alphabetic byte");
        require(set_locale(LC_CTYPE, "English_United States.1252"), "switch to the legacy locale with a nonbreaking space");
    };
    prepare_words();
    editor.edit(0x08, false, true);  // Ctrl+Backspace
    require(editor.draft() == "A\xa0" && editor.cursor() == 2 && editor.anchor() == 2,
            "backward word deletion stops at the legacy CRT whitespace byte");
    editor.edit(0x08, false, true);
    require(editor.draft().empty() && editor.cursor() == 0 && editor.anchor() == 0,
            "backward word deletion skips legacy CRT whitespace");

    prepare_words();
    editor.edit(0x25, false, true);  // Ctrl+Left
    require(editor.cursor() == 0 && editor.anchor() == 0, "word navigation still uses literal spaces");
    editor.edit(0x2e, false, true);  // Ctrl+Delete
    require(editor.draft() == "\xa0" "B" && editor.cursor() == 0 && editor.anchor() == 0,
            "forward word deletion stops at the legacy CRT whitespace byte");
    editor.edit(0x2e, false, true);
    require(editor.draft().empty() && editor.cursor() == 0 && editor.anchor() == 0,
            "forward word deletion skips legacy CRT whitespace");
    require(set_locale(LC_CTYPE, "C"), "restore the legacy CRT C locale");
    FreeLibrary(crt);
}

void check_history_recall_limit() {
    const auto full_draft = std::string(126, 'a') + '!';
    for (const bool byte_input : {false, true}) {
        HudPanelComposer editor(byte_input);
        HudPanelOutbox outbox;
        require(editor.insert(full_draft, true) && editor.submit(outbox) == HudPanelSubmitResult::queued,
                "submit 127 pasted bytes");
        require(outbox.front() && outbox.front()->text == full_draft, "publish all 127 bytes");
        editor.edit(0x26, false, false);
        const auto recalled = std::string_view(full_draft).substr(0, byte_input ? 126 : 127);
        require(editor.draft() == recalled && editor.cursor() == recalled.size() && editor.anchor() == recalled.size(),
                "recall at the mode's history limit with selection collapsed to the end");
        editor.edit(0x28, false, false);
        require(editor.draft().empty() && editor.cursor() == 0 && editor.anchor() == 0,
                "leave history with an empty draft");
    }
}

void check_native_outbox() {
    HudPanelComposer editor;
    HudPanelOutbox outbox;
    outbox.native_mode = true;
    require(editor.insert("  ", false), "prepare native blank draft");
    editor.edit(0x41, false, true);
    require(editor.submit(outbox) == HudPanelSubmitResult::empty && editor.draft() == "  " &&
            editor.cursor() == editor.anchor() && !outbox.front(), "native submit failure collapses the selection");
    editor.open();

    constexpr size_t max_name = opendrip::hud_panel_slot_size - 9;
    outbox.publish_roster(std::string(max_name + 1, 'x'), true);
    require(!outbox.front(), "roster text cannot exceed the slot payload");
    outbox.publish_roster(std::string(max_name, 'x'), true);
    const auto* event = outbox.front();
    require(event && event->tag == HudPanelSlotTag::roster_add && event->text.size() == max_name,
            "maximum roster name fits exactly");
    std::array<uint8_t, opendrip::hud_panel_slot_size> bytes;
    event->copy_slot(bytes.data());
    require(bytes.front() == 1 && bytes[4] == 0 && bytes[5] == 4 && bytes[8] == 'x' && bytes.back() == 0,
            "maximum roster name serializes with its terminating NUL");

    for (size_t index = 1; index < opendrip::hud_panel_slot_count - 1; ++index) {
        outbox.publish_roster("Player", false);
    }
    require(outbox.full() && editor.insert("  dropped  ", false) &&
            editor.submit(outbox) == HudPanelSubmitResult::dropped && editor.draft().empty(),
            "native full queue discards the new event and accepts the draft");
    editor.edit(0x26, false, false);
    require(editor.draft() == "  dropped  ", "recall native draft accepted during overflow");
    editor.open();
    while (outbox.front()) {
        require(outbox.front()->tag != HudPanelSlotTag::submission, "roster queue order stays intact on overflow");
        outbox.pop();
    }
    require(editor.insert("next", false) && editor.submit(outbox) == HudPanelSubmitResult::queued,
            "enqueue after native drop");
    event = outbox.front();
    require(event && event->tag == HudPanelSlotTag::submission && event->sequence == 2 && event->text == "next",
            "native drop consumes the first sequence number");
}

void check_outbound_slot_reuse() {
    HudPanelOutbox outbox;
    outbox.native_mode = true;
    constexpr size_t slot_count = opendrip::hud_panel_slot_count;
    constexpr size_t slot_size = opendrip::hud_panel_slot_size;
    const auto take = [&] {
        std::array<uint8_t, slot_size> bytes;
        require(outbox.front(), "outbound event must be available");
        outbox.front()->copy_slot(bytes.data());
        outbox.pop();
        return bytes;
    };

    outbox.publish_roster(std::string(300, 'A'), true);
    const auto previous_roster = take();
    require(previous_roster[308] == 0 && previous_roster.back() == 0, "fresh slots start at zero");
    outbox.submit("previous");
    const auto previous_submission = take();
    for (size_t index = 2; index < slot_count; ++index) {
        outbox.publish_roster("filler", true);
        outbox.pop();
    }

    outbox.submit("new");
    outbox.publish_roster("B", false);
    outbox.native_mode = false;
    const auto reused_submission = take();
    require(reused_submission[0] == 4 && reused_submission[4] == 4 && reused_submission[5] == 1 &&
            reused_submission[8] == 2 && reused_submission[12] == 'n' && reused_submission[15] == 0,
            "write the new submission tag, length, sequence and text");
    require(std::all_of(reused_submission.begin() + 15, reused_submission.begin() + 0x10c,
                        [](uint8_t byte) { return byte == 0; }) &&
            std::equal(reused_submission.begin() + 0x10c, reused_submission.end(), previous_roster.begin() + 0x10c),
            "zero the fixed submission text field and retain the previous roster tail after wraparound");
    const auto reused_roster = take();
    require(reused_roster[0] == 2 && reused_roster[4] == 2 && reused_roster[8] == 'B' && reused_roster[9] == 0 &&
            std::equal(reused_roster.begin() + 10, reused_roster.end(), previous_submission.begin() + 10),
            "retain the previous submission after a short native roster event and mode switch");

    for (size_t index = 2; index < slot_count; ++index) {
        outbox.submit("filler");
        outbox.pop();
    }
    outbox.submit("default");
    const auto default_submission = take();
    require(std::all_of(default_submission.begin() + 0x10c, default_submission.end(),
                        [](uint8_t byte) { return byte == 0; }), "default writes clear the reused slot tail");
}

}

int main() {
    try {
        check_edits();
        check_input_limits();
        check_empty_paste();
        check_byte_input();
        check_submissions();
        check_history_reopen();
        check_history_recall_limit();
        check_native_outbox();
        check_outbound_slot_reuse();
        check_legacy_byte_classification();
        std::cout << "Panel composer edits, UTF-8 bounds, history and submissions passed\n";
    } catch (const std::runtime_error& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
