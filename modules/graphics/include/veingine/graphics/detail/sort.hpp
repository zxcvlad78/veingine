#pragma once
#include <stdint.h>
namespace veingine::graphics::detail {
template <typename T, typename Less> bool sort(T *items, uint32_t n, Less less) {
    bool sorted = true;
    for (uint32_t i = 1; i < n; ++i)
        if (less(items[i], items[i - 1])) {
            sorted = false;
            break;
        }
    if (sorted)
        return false;
    auto sift = [&](uint32_t root, uint32_t count) {
        while (root < count / 2) {
            uint32_t child = root * 2 + 1;
            if (child + 1 < count && less(items[child], items[child + 1]))
                ++child;
            if (!less(items[root], items[child]))
                break;
            T temp = items[root];
            items[root] = items[child];
            items[child] = temp;
            root = child;
        }
    };
    for (uint32_t i = n / 2; i; --i)
        sift(i - 1, n);
    for (uint32_t i = n; i > 1; --i) {
        T temp = items[0];
        items[0] = items[i - 1];
        items[i - 1] = temp;
        sift(0, i - 1);
    }
    return true;
}
} // namespace veingine::graphics::detail
