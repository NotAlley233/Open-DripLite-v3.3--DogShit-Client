#include "modules/combat/reach_history.hpp"

#include <array>
#include <iostream>
#include <vector>

namespace {

using opendrip::ReachHistory;
using opendrip::ReachHistoryCandidate;
using opendrip::ReachHistoryPoint;

ReachHistoryPoint point(double x, double y, double z) {
    return ReachHistoryPoint{x, y, z};
}

bool check(const ReachHistory& history, std::size_t size, const ReachHistoryPoint& last) {
    const auto* positions = history.find(1);
    if (!positions || positions->size() != size) return false;
    return (*positions)[size - 1] == last;
}

}

int main() {
    const ReachHistoryPoint local = point(0, 0, 0);
    const std::vector<ReachHistoryCandidate> closing{
        {1, point(10, 0, 0)}, {1, point(9, 0, 0)}, {1, point(8, 0, 0)},
        {1, point(9, 0, 0)}, {1, point(7, 0, 0)}};
    {
        ReachHistory history;
        history.sample(local, {closing[0]}, 4, 10, false, true);
        history.sample(local, {closing[1]}, 4, 10, false, true);
        history.sample(local, {closing[2]}, 4, 10, false, true);
        history.sample(local, {closing[3]}, 4, 10, false, true);
        history.sample(local, {closing[4]}, 4, 10, false, true);
        if (!check(history, 4, point(7, 0, 0))) {
            std::cerr << "require_chase kept a receding sample or lost a closing one\n";
            return 1;
        }
    }
    {
        ReachHistory history;
        for (const auto& candidate : closing) {
            history.sample(local, {candidate}, 4, 10, false, false);
        }
        if (!check(history, closing.size(), point(7, 0, 0))) {
            std::cerr << "disabled require_chase dropped a sample\n";
            return 1;
        }
    }
    {
        ReachHistory history;
        const std::vector<ReachHistoryCandidate> moving_away{
            {1, point(5, 0, 0)}, {1, point(6, 0, 0)}, {1, point(7, 0, 0)}};
        for (const auto& candidate : moving_away) {
            history.sample(local, {candidate}, 4, 10, false, true);
        }
        if (!check(history, 1, point(5, 0, 0))) {
            std::cerr << "require_chase appended a target that never closed the gap\n";
            return 1;
        }
    }
    {
        ReachHistory history;
        history.sample(local, {{1, point(5, 0, 0)}}, 4, 10, false, true);
        history.sample(local, {{1, point(9, 0, 0)}}, 4, 10, false, true);
        history.sample(local, {{1, point(7, 0, 0)}}, 4, 10, false, true);
        if (!check(history, 2, point(7, 0, 0))) {
            std::cerr << "a closing sample was compared with the last appended point\n";
            return 1;
        }
    }
    {
        ReachHistory history;
        history.sample(local, {{1, point(5, 0, 0)}}, 4, 10, false, true);
        const auto moved = point(-10, 0, 0);
        history.sample(moved, {{1, point(-15, 0, 0)}}, 4, 10, false, true);
        history.sample(moved, {{1, point(-16, 0, 0)}}, 4, 10, false, true);
        if (!check(history, 1, point(5, 0, 0))) {
            std::cerr << "a receding sample was appended after local movement\n";
            return 1;
        }
    }
    std::cout << "require-chase state passed\n";
    return 0;
}
