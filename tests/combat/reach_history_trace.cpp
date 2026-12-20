#include "modules/combat/reach_history.hpp"
#include "modules/combat/reach_history_layout.hpp"

#include <iomanip>
#include <iostream>
#include <limits>
#include <set>

namespace {

bool read_point(opendrip::ReachHistoryPoint& point) {
    return static_cast<bool>(std::cin >> point[0] >> point[1] >> point[2]);
}

void print_history(const opendrip::ReachHistory& history, const std::set<int32_t>& ids) {
    std::size_t count = 0;
    for (const auto id : ids) {
        count += history.find(id) != nullptr;
    }
    std::cout << count;
    for (const auto id : ids) {
        if (const auto* positions = history.find(id)) {
            std::cout << ' ' << id << ' ' << positions->size();
            for (const auto& position : *positions) {
                for (const auto axis : position) {
                    std::cout << ' ' << axis;
                }
            }
        }
    }
    std::cout << '\n';
}

bool sample(opendrip::ReachHistory& history, std::set<int32_t>& ids) {
    float range;
    int32_t length;
    bool reset;
    opendrip::ReachHistoryPoint local;
    std::size_t count;
    if (!(std::cin >> range >> length >> reset) || !read_point(local) || !(std::cin >> count)) {
        return false;
    }
    std::vector<opendrip::ReachHistoryCandidate> candidates;
    candidates.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        opendrip::ReachHistoryCandidate candidate;
        bool eligible;
        if (!(std::cin >> candidate.id >> eligible) || !read_point(candidate.position)) {
            return false;
        }
        ids.insert(candidate.id);
        if (eligible) {
            candidates.push_back(candidate);
        }
    }
    history.sample(local, candidates, range, length, reset);
    return true;
}

bool draw(const opendrip::ReachHistory& history) {
    opendrip::ReachHistoryPoint origin;
    float height;
    std::size_t count;
    if (!read_point(origin) || !(std::cin >> height >> count)) {
        return false;
    }
    std::vector<std::array<double, 16>> models;
    for (std::size_t i = 0; i < count; ++i) {
        int32_t id;
        if (!(std::cin >> id)) {
            return false;
        }
        if (const auto* positions = history.find(id)) {
            const auto boxes = opendrip::layout_reach_history(*positions, origin, height);
            models.insert(models.end(), boxes.begin(), boxes.end());
        }
    }
    std::cout << models.size();
    for (const auto& model : models) {
        for (const auto element : model) {
            std::cout << ' ' << element;
        }
    }
    std::cout << '\n';
    return true;
}

}

int main() {
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    opendrip::ReachHistory history;
    std::set<int32_t> ids;
    char command;
    while (std::cin >> command) {
        switch (command) {
            case 'S':
                if (!sample(history, ids)) return 1;
                break;
            case 'C': history.clear(); break;
            case 'R': history.reset(); break;
            case 'D':
                if (!draw(history)) return 1;
                continue;
            default: return 1;
        }
        print_history(history, ids);
    }
    return std::cin.eof() ? 0 : 1;
}
