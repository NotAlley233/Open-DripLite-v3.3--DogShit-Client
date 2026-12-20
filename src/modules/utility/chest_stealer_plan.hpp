#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace opendrip {

struct Module15Item {
    int32_t slot = -1;
    int32_t group = 12;
    int32_t item_id = 0;
    int32_t count = 0;
    // Tool groups 4 and 5 use speed. Weapon group 6 uses attack damage.
    float rating = 0.0f;
    // Armor groups 0 through 3 use material rank and protection.
    // Groups 4 through 7 use the enchantment levels recorded by the item bridge.
    int32_t primary_rank = 0;
    int32_t secondary_rank = 0;
};

struct Module15PlanOptions {
    int32_t group11_limit = 0;
    int32_t other_group_limit = 0;
};

class Module15Plan {
public:
    // Items carry absolute slot indexes in the order the host visited them.
    void build(const std::vector<Module15Item>& container, const std::vector<Module15Item>& inventory,
               const Module15PlanOptions& options);
    std::optional<int32_t> take_next() noexcept;
    void clear() noexcept;

private:
    std::vector<int32_t> slots_;
    std::size_t next_ = 0;
};

}
