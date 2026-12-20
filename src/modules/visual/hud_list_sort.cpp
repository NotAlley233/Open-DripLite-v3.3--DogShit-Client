#include "hud_list_internal.hpp"

#include <utility>

namespace opendrip {

namespace {

using Entry = MeasuredHudModule;

struct WidthOrder {
    uint64_t now;
    float compared_width = 0.0f;

    bool before(const Entry& left, const Entry& right) {
        const auto elapsed = now - left.module->transition_ms;
        float a = left.width;
        float b = right.width;
        if (elapsed < hud_transition_ms) {
            const float eased = hud_ease(elapsed, hud_transition_ms);
            // Both widths are animated with the first operand's module state.
            if (left.module->enabled) {
                a *= eased;
                b *= eased;
            } else {
                a -= a * eased;
                b -= b * eased;
            }
        }
        if (a > compared_width) {
            compared_width = b > a ? b : a;
        } else if (b > compared_width) {
            compared_width = b;
        }
        return left.width > right.width;
    }
};

void order_three(Entry& a, Entry& b, Entry& c, WidthOrder& order) {
    if (!order.before(b, a)) {
        if (order.before(c, b)) {
            std::swap(b, c);
            if (order.before(b, a)) {
                std::swap(a, b);
            }
        }
    } else if (order.before(c, b)) {
        std::swap(a, c);
    } else {
        std::swap(a, b);
        if (order.before(c, b)) {
            std::swap(b, c);
        }
    }
}

void insert_at(Entry* first, Entry* candidate, WidthOrder& order) {
    const Entry value = *candidate;
    auto* hole = candidate;
    do {
        *hole = *(hole - 1);
        --hole;
    } while (hole != first && order.before(value, *(hole - 1)));
    *hole = value;
}

void order_small(Entry* first, Entry* last, WidthOrder& order) {
    const auto count = last - first;
    if (count < 2) {
        return;
    }
    if (count == 2) {
        if (order.before(first[1], first[0])) {
            std::swap(first[0], first[1]);
        }
        return;
    }
    order_three(first[0], first[1], first[2], order);
    for (auto* current = first + 3; current != last; ++current) {
        // The fourth and fifth slots first compare to their immediate
        // predecessor. Adjacent swaps keep the comparison operands live.
        auto* position = current;
        while (position != first && order.before(*position, *(position - 1))) {
            std::swap(*position, *(position - 1));
            --position;
        }
    }
}

bool insertion_pass(Entry* first, Entry* last, WidthOrder& order, bool partial, bool leftmost) {
    if (last - first <= 5 && partial) {
        order_small(first, last, order);
        return true;
    }
    Entry* bound = leftmost ? first : first - 1;
    auto* current = leftmost ? first + 1 : first;
    if (partial) {
        order_three(first[0], first[1], first[2], order);
        current = first + 3;
        bound = first;
    }
    int moves = 0;
    for (; current != last; ++current) {
        if (order.before(*current, *(current - 1))) {
            insert_at(bound, current, order);
            if (partial && ++moves == 8) {
                return current + 1 == last;
            }
        }
    }
    return true;
}

void sift_down(Entry* first, size_t count, size_t root, WidthOrder& order) {
    const Entry value = first[root];
    size_t child = root * 2 + 1;
    if (child >= count) {
        return;
    }
    if (child + 1 < count && order.before(first[child], first[child + 1])) {
        ++child;
    }
    if (order.before(first[child], value)) {
        return;
    }
    do {
        first[root] = first[child];
        root = child;
        if (root >= count / 2) {
            break;
        }
        child = root * 2 + 1;
        if (child + 1 < count && order.before(first[child], first[child + 1])) {
            ++child;
        }
    } while (!order.before(first[child], value));
    first[root] = value;
}

void heap_sort(Entry* first, size_t count, WidthOrder& order) {
    for (size_t root = count / 2; root > 0;) {
        sift_down(first, count, --root, order);
    }
    for (; count > 1; --count) {
        const Entry top = first[0];
        size_t hole = 0;
        while (hole < count / 2) {
            size_t child = hole * 2 + 1;
            if (child + 1 < count && order.before(first[child], first[child + 1])) {
                ++child;
            }
            first[hole] = first[child];
            hole = child;
        }

        if (hole == count - 1) {
            first[hole] = top;
            continue;
        }
        const Entry replacement = first[count - 1];
        first[count - 1] = top;
        while (hole > 0) {
            const auto parent = (hole - 1) / 2;
            if (!order.before(first[parent], replacement)) {
                break;
            }
            first[hole] = first[parent];
            hole = parent;
        }
        first[hole] = replacement;
    }
}

Entry* partition_equal_left(Entry* first, Entry* last, WidthOrder& order) {
    const Entry pivot = *first;
    auto* left = first;
    auto* right = last;
    order.before(*(last - 1), pivot);
    do { ++left; } while (left != last && !order.before(pivot, *left));
    if (left < right) {
        do { --right; } while (right != first && order.before(pivot, *right));
    }
    while (left < right) {
        std::swap(*left, *right);
        do { ++left; } while (left != last && !order.before(pivot, *left));
        do { --right; } while (right != first && order.before(pivot, *right));
    }
    auto* position = left - 1;
    if (position != first) {
        *first = *position;
    }
    *position = pivot;
    return position;
}

std::pair<Entry*, bool> partition_equal_right(Entry* first, Entry* last, WidthOrder& order) {
    const Entry pivot = *first;
    auto* left = first;
    auto* right = last;
    order.before(pivot, *(last - 1));
    do { ++left; } while (left != last && order.before(*left, pivot));
    if (left < right) {
        do { --right; } while (right != first && !order.before(*right, pivot));
    }
    const bool already_partitioned = left >= right;
    while (left < right) {
        std::swap(*left, *right);
        do { ++left; } while (left != last && order.before(*left, pivot));
        do { --right; } while (right != first && !order.before(*right, pivot));
    }
    auto* position = left - 1;
    if (position != first) {
        *first = *position;
    }
    *position = pivot;
    return {position, already_partitioned};
}

void set_pivot(Entry* first, Entry* last, WidthOrder& order) {
    const auto count = last - first;
    auto* middle = first + count / 2;
    if (count > 128) {
        order_three(first[0], *middle, *(last - 1), order);
        order_three(first[1], *(middle - 1), *(last - 2), order);
        order_three(first[2], *(middle + 1), *(last - 3), order);
        order_three(*(middle - 1), *middle, *(middle + 1), order);
        std::swap(*first, *middle);
    } else {
        order_three(*middle, *first, *(last - 1), order);
    }
}

void sort_range(Entry* first, Entry* last, int depth, bool leftmost, WidthOrder& order) {
    while (true) {
        const auto count = last - first;
        if (count <= 5) {
            order_small(first, last, order);
            return;
        }
        if (count < 24) {
            insertion_pass(first, last, order, false, leftmost);
            return;
        }
        if (depth == 0) {
            heap_sort(first, static_cast<size_t>(count), order);
            return;
        }
        --depth;
        set_pivot(first, last, order);
        if (!leftmost && !order.before(*(first - 1), *first)) {
            first = partition_equal_left(first, last, order) + 1;
            continue;
        }

        const auto [pivot, separated] = partition_equal_right(first, last, order);
        if (separated) {
            const bool left_done = insertion_pass(first, pivot, order, true, true);
            const bool right_done = insertion_pass(pivot + 1, last, order, true, true);
            if (right_done) {
                if (left_done) {
                    return;
                }
                last = pivot;
                continue;
            }
            if (left_done) {
                first = pivot + 1;
                continue;
            }
        }
        sort_range(first, pivot, depth, leftmost, order);
        first = pivot + 1;
        leftmost = false;
    }
}

}

float sort_hud_modules(MeasuredHudModule* first, MeasuredHudModule* last, uint64_t now_ms) {
    WidthOrder order{now_ms};
    int depth = 0;
    for (auto count = last - first; count > 1; count /= 2) {
        depth += 2;
    }
    sort_range(first, last, depth, true, order);
    return order.compared_width;
}

}
