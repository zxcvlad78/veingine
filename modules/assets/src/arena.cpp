#include "internal.hpp"
#include <stdlib.h>

namespace veingine::assets {
struct ArenaBlock {
    ArenaBlock *next;
    size_t size, capacity, used;
};
namespace detail {

void *budget_alloc(AssetServer *s, size_t size, AssetStatus *status) {
    size_t live = __atomic_load_n(&s->payload_bytes, __ATOMIC_RELAXED);
    do {
        if (size > s->config.max_payload_bytes - live) {
            *status = ASSET_LIMIT;
            return nullptr;
        }
    } while (!__atomic_compare_exchange_n(&s->payload_bytes, &live, live + size, false, __ATOMIC_RELAXED,
                                          __ATOMIC_RELAXED));
    void *p = malloc(size);
    if (!p) {
        __atomic_fetch_sub(&s->payload_bytes, size, __ATOMIC_RELAXED);
        *status = ASSET_MEMORY;
        return nullptr;
    }
    const size_t total = live + size;
    size_t peak = __atomic_load_n(&s->payload_peak, __ATOMIC_RELAXED);
    while (total > peak && !__atomic_compare_exchange_n(&s->payload_peak, &peak, total, false,
                                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
    *status = ASSET_OK;
    return p;
}
void budget_free(AssetServer *s, void *p, size_t size) {
    if (p) {
        free(p);
        __atomic_fetch_sub(&s->payload_bytes, size, __ATOMIC_RELAXED);
    }
}
void arena_clear(AssetArena *a) {
    while (a->head) {
        auto *b = a->head;
        a->head = b->next;
        budget_free(a->server, b, b->size);
    }
    a->status = ASSET_OK;
}
bool arena_owns(const AssetArena *a, const void *p) {
    const auto addr = reinterpret_cast<uintptr_t>(p);
    for (auto *b = a->head; b; b = b->next) {
        const auto start = reinterpret_cast<uintptr_t>(b + 1);
        if (addr >= start && addr - start < b->used)
            return true;
    }
    return false;
}
} // namespace detail

static void *from_block(ArenaBlock *b, size_t size, size_t alignment) {
    if (!b)
        return nullptr;
    auto *base = reinterpret_cast<uint8_t *>(b + 1);
    const auto current = reinterpret_cast<uintptr_t>(base + b->used);
    const size_t pad = (alignment - (current & (alignment - 1))) & (alignment - 1);
    if (pad > b->capacity - b->used || size > b->capacity - b->used - pad)
        return nullptr;
    b->used += pad + size;
    return base + b->used - size;
}
void *asset_allocate(AssetArena *a, size_t size, size_t alignment) {
    if (!a || !a->server)
        return nullptr;
    if (!size || !alignment || (alignment & (alignment - 1))) {
        a->status = ASSET_INVALID;
        return nullptr;
    }
    if (auto *p = from_block(a->head, size, alignment)) {
        a->status = ASSET_OK;
        return p;
    }
    // malloc supplies max_align_t alignment. For ordinary alignments the
    // fresh block's post-header padding is known exactly; over-aligned
    // requests retain the conservative worst-case bound.
    const size_t padding = alignment <= alignof(max_align_t) ?
        (alignment - (sizeof(ArenaBlock) & (alignment - 1))) & (alignment - 1) : alignment - 1;
    if (size > SIZE_MAX - padding || size + padding > SIZE_MAX - sizeof(ArenaBlock)) {
        a->status = ASSET_LIMIT;
        return nullptr;
    }
    const size_t need = size + padding;
    const auto &cfg = a->server->config;
    // Most resident resources consist of one allocation; don't retain an
    // entire target-size block for each tiny asset. Existing block pointers
    // never move. Grow only when this arena actually needs another block.
    size_t reserve = cfg.arena_initial_block_bytes;
    if (a->head) {
        const size_t previous = a->head->capacity;
        reserve = previous <= cfg.arena_block_bytes / 2 ? previous * 2 : cfg.arena_block_bytes;
    }
    size_t capacity = reserve > need ? reserve : need;
    if (capacity > SIZE_MAX - sizeof(ArenaBlock))
        capacity = need;
    size_t total = capacity + sizeof(ArenaBlock);
    auto *block = static_cast<ArenaBlock *>(detail::budget_alloc(a->server, total, &a->status));
    // If the selected growth block would exceed the remaining global budget, still allow
    // an exact allocation instead of failing a tiny resource due to slack.
    if (!block && a->status == ASSET_LIMIT && capacity != need) {
        capacity = need;
        total = capacity + sizeof(ArenaBlock);
        block = static_cast<ArenaBlock *>(detail::budget_alloc(a->server, total, &a->status));
    }
    if (!block)
        return nullptr;
    *block = {a->head, total, capacity, 0};
    a->head = block;
    return from_block(block, size, alignment);
}
AssetStatus asset_allocation_status(const AssetArena *a) { return a ? a->status : ASSET_INVALID; }
} // namespace veingine::assets
