#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>

namespace opendrip {
namespace world_glyph_sort_detail {

template<class Glyph>
constexpr std::uint32_t style(const Glyph& glyph) {
    return static_cast<std::uint32_t>(glyph.style);
}

template<class Glyph>
void order_three(Glyph& first, Glyph& middle, Glyph& last) {
    if (style(middle) < style(first)) {
        if (style(last) < style(middle)) {
            std::swap(first, last);
            return;
        }
        std::swap(first, middle);
    }
    if (style(last) < style(middle)) {
        std::swap(middle, last);
        if (style(middle) < style(first)) {
            std::swap(first, middle);
        }
    }
}

template<class Glyph>
bool insertion_sort(Glyph* glyphs, std::size_t size, std::size_t first_unsorted, std::size_t move_limit) {
    std::size_t moves = 0;
    for (std::size_t index = first_unsorted; index < size; ++index) {
        const auto key = style(glyphs[index]);
        if (key >= style(glyphs[index - 1])) {
            continue;
        }
        auto value = std::move(glyphs[index]);
        auto hole = index;
        do {
            glyphs[hole] = std::move(glyphs[hole - 1]);
            --hole;
        } while (hole > 0 && key < style(glyphs[hole - 1]));
        glyphs[hole] = std::move(value);
        if (++moves == move_limit) {
            return index + 1 == size;
        }
    }
    return true;
}

template<class Glyph>
bool try_insertion_sort(Glyph* glyphs, std::size_t size) {
    if (size <= 5) {
        return insertion_sort(glyphs, size, 1, size);
    }
    order_three(glyphs[0], glyphs[1], glyphs[2]);
    return insertion_sort(glyphs, size, 3, 8);
}

template<class Glyph>
std::size_t larger_child(const Glyph* heap, std::size_t size, std::size_t parent) {
    const auto left = 2 * parent + 1;
    const auto right = left + 1;
    return right < size && style(heap[left]) < style(heap[right]) ? right : left;
}

template<class Glyph>
void heap_sort(Glyph* heap, std::size_t size) {
    for (auto start = size / 2; start != 0; --start) {
        auto hole = start - 1;
        const auto key = style(heap[hole]);
        auto child = larger_child(heap, size, hole);
        if (style(heap[child]) < key) {
            continue;
        }
        auto value = std::move(heap[hole]);
        for (;;) {
            heap[hole] = std::move(heap[child]);
            hole = child;
            if (hole >= size / 2) {
                break;
            }
            child = larger_child(heap, size, hole);
            if (style(heap[child]) < key) {
                break;
            }
        }
        heap[hole] = std::move(value);
    }
    while (size > 1) {
        auto root = std::move(heap[0]);
        std::size_t hole = 0;
        while (hole < size / 2) {
            const auto child = larger_child(heap, size, hole);
            heap[hole] = std::move(heap[child]);
            hole = child;
        }
        auto& last = heap[size - 1];
        if (hole != size - 1) {
            const auto key = style(last);
            auto value = std::move(last);
            while (hole > 0 && style(heap[(hole - 1) / 2]) < key) {
                const auto parent = (hole - 1) / 2;
                heap[hole] = std::move(heap[parent]);
                hole = parent;
            }
            heap[hole] = std::move(value);
        }
        last = std::move(root);
        --size;
    }
}

template<bool EqualOnLeft, class Glyph>
std::pair<std::size_t, bool> partition(Glyph* glyphs, std::size_t size) {
    const auto pivot = style(glyphs[0]);
    const auto belongs_left = [pivot](const Glyph& glyph) {
        if constexpr (EqualOnLeft) {
            return style(glyph) <= pivot;
        } else {
            return style(glyph) < pivot;
        }
    };
    std::size_t left = 1;
    auto right = size;
    const auto scan = [&] {
        while (left < size && belongs_left(glyphs[left])) {
            ++left;
        }
        while (left < right && !belongs_left(glyphs[right - 1])) {
            --right;
        }
        if (left < right) {
            --right;
        }
    };
    scan();
    const bool already_partitioned = left >= right;
    while (left < right) {
        std::swap(glyphs[left], glyphs[right]);
        ++left;
        scan();
    }
    const auto pivot_index = left - 1;
    if (pivot_index != 0) {
        std::swap(glyphs[0], glyphs[pivot_index]);
    }
    return {pivot_index, already_partitioned};
}

template<class Glyph>
void sort(Glyph* glyphs, std::size_t size, int depth, bool leftmost) {
    while (size > 1) {
        if (size < 24) {
            insertion_sort(glyphs, size, 1, size);
            return;
        }
        if (depth == 0) {
            heap_sort(glyphs, size);
            return;
        }
        --depth;
        const auto middle = size / 2;
        const auto last = size - 1;
        if (size > 128) {
            order_three(glyphs[0], glyphs[middle], glyphs[last]);
            order_three(glyphs[1], glyphs[middle - 1], glyphs[last - 1]);
            order_three(glyphs[2], glyphs[middle + 1], glyphs[last - 2]);
            order_three(glyphs[middle - 1], glyphs[middle], glyphs[middle + 1]);
            std::swap(glyphs[0], glyphs[middle]);
        } else {
            order_three(glyphs[middle], glyphs[0], glyphs[last]);
        }

        // A preceding pivot equal to this one bounds the entire low partition.
        if (!leftmost && style(glyphs[0]) <= style(glyphs[-1])) {
            const auto advance = partition<true>(glyphs, size).first + 1;
            glyphs += advance;
            size -= advance;
            continue;
        }
        const auto [pivot_index, already_partitioned] = partition<false>(glyphs, size);
        auto* const high = glyphs + pivot_index + 1;
        const auto high_size = size - pivot_index - 1;
        if (already_partitioned) {
            // An ordered partition gets up to eight insertions before resuming quicksort.
            const bool low_sorted = try_insertion_sort(glyphs, pivot_index);
            const bool high_sorted = try_insertion_sort(high, high_size);
            if (high_sorted) {
                if (low_sorted) {
                    return;
                }
                size = pivot_index;
                continue;
            }
            if (low_sorted) {
                glyphs = high;
                size = high_size;
                continue;
            }
        }
        sort(glyphs, pivot_index, depth, leftmost);
        glyphs = high;
        size = high_size;
        leftmost = false;
    }
}

} // namespace world_glyph_sort_detail

// Keep equal styles in the same permutation as the captured world-font upload.
template<class Glyph>
void sort_world_glyphs(Glyph* glyphs, std::size_t size) {
    int depth = 0;
    for (auto count = size; count > 1; count /= 2) {
        depth += 2;
    }
    world_glyph_sort_detail::sort(glyphs, size, depth, true);
}

} // namespace opendrip
