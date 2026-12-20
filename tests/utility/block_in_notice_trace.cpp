#include "../../src/modules/utility/block_in.hpp"
#include "../../src/modules/visual/notifications.hpp"

#include <iostream>
#include <string_view>

using namespace opendrip;

namespace {

bool exercise_completion(bool skip_ray, bool restore_view, bool lowercase) {
    constexpr Module39Cell target{0, 3, 1};
    const Module39BlockQueries blocks{
        &skip_ray,
        [](void* context, Module39Cell cell) {
            return cell == Module39Cell{0, 4, 1} ||
                   (*static_cast<bool*>(context) && cell == Module39Cell{0, 7, 0});
        },
        [](void*, Module39Cell) { return false; },
    };
    const Module39PhaseOneQueries targets{
        &skip_ray,
        [](void*) { return Module39Crosshair{Module39HitKind::block, target}; },
        [](void*) -> std::optional<int32_t> { return 1; },
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        [](void* context, const Module39Target&) { return *static_cast<bool*>(context) ? 0 : 1; },
    };
    const Module39InventoryAccess inventory{
        nullptr,
        [](void*, bool) -> std::optional<Module39InventoryFrame> {
            return Module39InventoryFrame{true, 0, {1, Module39BlockItem::solid}, Module39BlockItem::other, {}};
        },
        [](void*) -> std::optional<int32_t> { return 0; },
        [](void*, int32_t) { return true; },
    };
    const Module39ActionHost actions{
        nullptr,
        [](void*, Module39Angles, double, float) -> std::optional<Module39Cell> { return std::nullopt; },
        [](void*, float, float) {},
    };
    const Module39Options options{81, false, restore_view, false, 5.0f, 0, 0};
    Module39ActionFrame frame{};
    frame.position = {0.5, 5.0, 0.5};
    frame.previous_position = frame.position;
    frame.elapsed = 0.05;
    Module39 module;
    module.sample_sensitivity(0.5f);
    module.key(options, 81, false, true);
    const auto stage_one = [&] { module.phase_one(options, frame, true, blocks, targets, inventory, actions); };
    stage_one();
    stage_one();
    if (skip_ray) {
        module.phase_four(options, frame, actions);
    }
    stage_one();
    if (!module.blocks_axe_switch() || module.take_notice()) {
        return false;
    }
    stage_one();
    const auto notice = module.take_notice();
    if (restore_view) {
        if (!module.blocks_axe_switch() || notice) {
            return false;
        }
        module.phase_four(options, frame, actions);
        return !module.blocks_axe_switch() && !module.take_notice();
    }
    if (module.blocks_axe_switch() || !notice || notice->body != Module39NoticeBody::target_skipped ||
        module.take_notice()) {
        return false;
    }
    const auto event = notice->hud_event(lowercase);
    const auto reason_one_event = Module39NoticeRequest{Module39NoticeBody::reason_one}.hud_event(lowercase);
    if (!event || !reason_one_event ||
        std::string_view(reason_one_event->message) != "Not enough blocks") {
        return false;
    }
    constexpr uint64_t now = 1234;
    HudNoticeQueue queue;
    queue.push(*event, now);
    stage_one();
    module.phase_four(options, frame, actions);
    if (module.take_notice() || queue.entries().size() != 1) {
        return false;
    }
    const auto& entry = queue.entries().front();
    if (!entry.title || !entry.message || *entry.title != (lowercase ? "block-in" : "Block-in") ||
        *entry.message != (lowercase ? "failed to find path" : "Failed to find path") ||
        entry.state.kind != notice->kind || entry.state.glyph != notice->glyph ||
        entry.state.animation_started_ms != now || entry.state.countdown_started_ms != now + 500 ||
        entry.state.duration_ms != notice->duration_millis) {
        return false;
    }
    queue.prune(now + 3499);
    if (queue.entries().size() != 1) {
        return false;
    }
    queue.prune(now + 3500);
    return queue.entries().empty();
}

bool exercise_no_usable_block_notice() {
    const Module39BlockQueries blocks{
        nullptr,
        [](void*, Module39Cell) { return false; },
        [](void*, Module39Cell) { return false; },
    };
    const Module39PhaseOneQueries targets{
        nullptr,
        [](void*) { return Module39Crosshair{Module39HitKind::miss, Module39Cell{-1, -1, -1}}; },
        [](void*) -> std::optional<int32_t> { return std::nullopt; },
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        [](void*, const Module39Target&) { return 1; },
    };
    bool usable = true;
    const Module39InventoryAccess inventory{
        &usable,
        [](void* context, bool) -> std::optional<Module39InventoryFrame> {
            const bool solid = *static_cast<bool*>(context);
            return Module39InventoryFrame{
                true, 0, {1, solid ? Module39BlockItem::solid : Module39BlockItem::other},
                Module39BlockItem::other, {}};
        },
        [](void*) -> std::optional<int32_t> { return 0; },
        [](void*, int32_t) { return true; },
    };
    const Module39ActionHost actions{
        nullptr,
        [](void*, Module39Angles, double, float) -> std::optional<Module39Cell> { return std::nullopt; },
        [](void*, float, float) {},
    };
    const Module39Options options{81, false, false, false, 5.0f, 0, 0};
    Module39ActionFrame frame{};
    frame.position = {0.5, 5.0, 0.5};
    frame.previous_position = frame.position;
    frame.elapsed = 0.05;
    Module39 module;
    module.sample_sensitivity(0.5f);
    module.key(options, 81, false, true);
    module.phase_one(options, frame, true, blocks, targets, inventory, actions);
    if (!module.blocks_axe_switch()) {
        return false;
    }
    usable = false;
    module.phase_one(options, frame, true, blocks, targets, inventory, actions);
    const auto notice = module.take_notice();
    return !module.blocks_axe_switch() && notice && notice->body == Module39NoticeBody::reason_one;
}

Module39Interlock initial_state(int state, bool centered) {
    Module39Interlock interlock;
    if (state > 0) {
        interlock.handle_key(81, 81, false, true);
        interlock.dispatch_stage_one(false);
    }
    if (state > 1) {
        interlock.dispatch_stage_one(true);
    }
    if (state > 2) {
        interlock.advance(false);
    }
    if (state > 3) {
        interlock.advance(false);
    }
    if (state > 4) {
        interlock.advance(true);
    }
    if (centered) {
        interlock.sample_center(0.5, 0.5, 0, 0);
    }
    return interlock;
}

}

int main() {
    if (!exercise_no_usable_block_notice()) {
        std::cerr << "no-usable-block completion missing\n";
        return 1;
    }
    for (bool skip_ray : {false, true}) {
        for (bool restore_view : {false, true}) {
            for (bool lowercase : {false, true}) {
                if (!exercise_completion(skip_ray, restore_view, lowercase)) {
                    std::cerr << "unexpected module completion for " << skip_ray << ' ' << restore_view << ' '
                              << lowercase << '\n';
                    return 1;
                }
            }
        }
    }
    {
        Module39Notice reason_one;
        reason_one.begin();
        reason_one.record(Module39NoticeReason::reason_one);
        reason_one.advance(Module39State::working, Module39State::idle);
        const auto request = reason_one.take();
        const auto event = request ? request->hud_event(false) : std::nullopt;
        if (!request || request->body != Module39NoticeBody::reason_one || !event ||
            std::string_view(event->message) != "Not enough blocks") {
            std::cerr << "reason_one producer missing\n";
            return 1;
        }
        Module39Notice forced;
        forced.force(Module39NoticeReason::reason_one);
        const auto forced_request = forced.take();
        if (!forced_request || forced_request->body != Module39NoticeBody::reason_one) {
            std::cerr << "reason_one force producer missing\n";
            return 1;
        }
    }
    Module39Notice notice;
    char operation;
    while (std::cin >> operation) {
        switch (operation) {
        case 'r': {
            uint32_t reason;
            std::cin >> reason;
            notice.record(static_cast<Module39NoticeReason>(reason));
            break;
        }
        case 'b':
            notice.begin();
            break;
        case 'c':
            // Explicit module reset does not touch this latch.
            break;
        case 'a': {
            int state;
            bool centered, restore;
            std::cin >> state >> centered >> restore;
            auto interlock = initial_state(state, centered);
            const auto previous = interlock.state();
            interlock.advance(restore);
            notice.advance(previous, interlock.state());
            const auto event = notice.take();
            if (event) {
                std::cout << static_cast<int>(event->body) << ' ' << event->kind << ' '
                          << static_cast<int>(event->glyph) << ' ' << event->duration_millis << '\n';
            } else {
                std::cout << "-\n";
            }
            if (notice.take()) {
                return 1;
            }
            break;
        }
        default:
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}
