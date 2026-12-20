#include "modules/utility/chest_stealer_plan.hpp"

#include <iostream>

namespace {

bool read_items(std::vector<opendrip::Module15Item>& result) {
    std::size_t count = 0;
    if (!(std::cin >> count)) {
        return false;
    }
    result.resize(count);
    for (auto& item : result) {
        if (!(std::cin >> item.slot >> item.group >> item.item_id >> item.count >> item.rating >>
              item.primary_rank >> item.secondary_rank)) {
            return false;
        }
    }
    return true;
}

}

int main() {
    opendrip::Module15Plan plan;
    opendrip::Module15PlanOptions options;
    std::vector<opendrip::Module15Item> container, inventory;
    while (std::cin >> options.group11_limit >> options.other_group_limit) {
        if (!read_items(container) || !read_items(inventory)) {
            return 1;
        }
        plan.build(container, inventory, options);
        if (const auto slot = plan.take_next()) {
            std::cout << *slot;
            while (const auto next = plan.take_next()) {
                std::cout << ' ' << *next;
            }
        } else {
            std::cout << '-';
        }
        std::cout << '\n';
    }
}
