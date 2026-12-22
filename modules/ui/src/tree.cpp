#include "tree_internal.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::ui {
namespace tree_detail {
bool same(ecs::EcsEntity a, ecs::EcsEntity b) { return a.index == b.index && a.generation == b.generation; }
bool valid_rect(ui::UiRect r) {
    return isfinite(r.x) && isfinite(r.y) && isfinite(r.width) && isfinite(r.height) && r.width >= 0 &&
           r.height >= 0 && isfinite(r.x + r.width) && isfinite(r.y + r.height);
}
ui::UiRect intersection(ui::UiRect a, ui::UiRect b) {
    float x = fmaxf(a.x, b.x), y = fmaxf(a.y, b.y);
    return {x, y, fmaxf(0, fminf(a.x + a.width, b.x + b.width) - x),
            fmaxf(0, fminf(a.y + a.height, b.y + b.height) - y)};
}
bool contains(ui::UiRect r, ui::UiPoint p) {
    return r.width > 0 && r.height > 0 && p.x >= r.x && p.x < r.x + r.width && p.y >= r.y &&
           p.y < r.y + r.height;
}
bool current(const UiTree *t) {
    if (!t || !t->valid || !t->world)
        return false;
    ecs::EcsQuery q{};
    return ecs::ecs_query_begin(t->world, {&t->ids.node, 1}, {}, &q) == ecs::ECS_OK &&
           q.version == t->version;
}
} // namespace tree_detail
static bool account(size_t &n, size_t count, size_t item) {
    if (count > (SIZE_MAX - n) / item)
        return false;
    n += count * item;
    return true;
}
UiTree *ui_tree_create(UiTreeConfig cfg) {
    if (!cfg.max_nodes || !cfg.max_grid_tracks || !isfinite(cfg.scroll_step) || cfg.scroll_step < 0 ||
        cfg.max_nodes > UINT32_MAX / 2 || cfg.max_grid_tracks == UINT32_MAX)
        return nullptr;
    uint32_t cap = 1;
    while (cap < cfg.max_nodes * 2) {
        if (cap > UINT32_MAX / 2)
            return nullptr;
        cap *= 2;
    }
    size_t n = sizeof(UiTree), tracks = size_t(cfg.max_grid_tracks) + 1;
    if (size_t(cfg.max_grid_tracks) > SIZE_MAX / cfg.max_grid_tracks)
        return nullptr;
    size_t cells = size_t(cfg.max_grid_tracks) * cfg.max_grid_tracks;
    if (!account(n, cfg.max_nodes, sizeof(Record) + 2 * sizeof(uint32_t)) ||
        !account(n, cap, sizeof(uint32_t)) || !account(n, tracks, 4 * sizeof(float)) || !account(n, cells, 1))
        return nullptr;
    auto *t = static_cast<UiTree *>(calloc(1, sizeof(UiTree)));
    if (!t)
        return nullptr;
    t->config = cfg;
    t->hash_capacity = cap;
    t->bytes = n;
    t->records = static_cast<Record *>(malloc(size_t(cfg.max_nodes) * sizeof(Record)));
    t->hash = static_cast<uint32_t *>(malloc(size_t(cap) * sizeof(uint32_t)));
    t->sorted = static_cast<uint32_t *>(malloc(size_t(cfg.max_nodes) * sizeof(uint32_t)));
    t->preorder = static_cast<uint32_t *>(malloc(size_t(cfg.max_nodes) * sizeof(uint32_t)));
    t->columns = static_cast<float *>(malloc(tracks * sizeof(float)));
    t->rows = static_cast<float *>(malloc(tracks * sizeof(float)));
    t->column_offsets = static_cast<float *>(malloc(tracks * sizeof(float)));
    t->row_offsets = static_cast<float *>(malloc(tracks * sizeof(float)));
    t->occupied = static_cast<uint8_t *>(malloc(cells));
    if (!t->records || !t->hash || !t->sorted || !t->preorder || !t->columns || !t->rows ||
        !t->column_offsets || !t->row_offsets || !t->occupied) {
        ui_tree_destroy(t);
        return nullptr;
    }
    return t;
}
void ui_tree_destroy(UiTree *t) {
    if (!t)
        return;
    free(t->records);
    free(t->hash);
    free(t->sorted);
    free(t->preorder);
    free(t->columns);
    free(t->rows);
    free(t->column_offsets);
    free(t->row_offsets);
    free(t->occupied);
    free(t);
}
UiTreeStats ui_tree_stats(const UiTree *t) { return t ? UiTreeStats{t->count, t->bytes} : UiTreeStats{}; }
ecs::EcsStatus ui_register_components(ecs::EcsWorld *world, UiComponents *out) {
    if (!world || !out)
        return ecs::ECS_INVALID;
    UiComponents ids{};
    const ecs::EcsComponentDesc descs[] = {
        {sizeof(Node), alignof(Node), ecs::ECS_ARCHETYPE},
        {sizeof(ComputedNode), alignof(ComputedNode), ecs::ECS_ARCHETYPE},
        {sizeof(Parent), alignof(Parent), ecs::ECS_ARCHETYPE},
        {sizeof(BackgroundColor), alignof(BackgroundColor), ecs::ECS_SPARSE},
        {sizeof(BorderColor), alignof(BorderColor), ecs::ECS_SPARSE},
        {sizeof(BorderRadius), alignof(BorderRadius), ecs::ECS_SPARSE},
        {sizeof(Text), alignof(Text), ecs::ECS_SPARSE},
        {sizeof(TextFont), alignof(TextFont), ecs::ECS_SPARSE},
        {sizeof(TextColor), alignof(TextColor), ecs::ECS_SPARSE},
        {sizeof(TextLayout), alignof(TextLayout), ecs::ECS_SPARSE},
        {sizeof(ImageNode), alignof(ImageNode), ecs::ECS_SPARSE},
        {sizeof(Visibility), alignof(Visibility), ecs::ECS_SPARSE},
        {sizeof(ScrollPosition), alignof(ScrollPosition), ecs::ECS_SPARSE},
        {sizeof(Interaction), alignof(Interaction), ecs::ECS_SPARSE},
        {sizeof(GridTemplate), alignof(GridTemplate), ecs::ECS_SPARSE},
        {sizeof(GridPlacement), alignof(GridPlacement), ecs::ECS_SPARSE}};
    ecs::EcsComponent *slots[] = {&ids.node,       &ids.computed,    &ids.parent, &ids.background,
                                  &ids.border,     &ids.radius,      &ids.text,   &ids.text_font,
                                  &ids.text_color, &ids.text_layout, &ids.image,  &ids.visibility,
                                  &ids.scroll,     &ids.interaction, &ids.grid,   &ids.placement};
    for (size_t i = 0; i < sizeof(descs) / sizeof(descs[0]); ++i) {
        auto s = ecs::ecs_register(world, descs[i], slots[i]);
        if (s != ecs::ECS_OK)
            return s;
    }
    auto status = ecs::ecs_require(world, ids.node, ids.computed);
    if (status != ecs::ECS_OK)
        return status;
    status = ecs::ecs_require(world, ids.node, ids.parent);
    if (status != ecs::ECS_OK)
        return status;
    *out = ids;
    return ecs::ECS_OK;
}
ecs::EcsStatus ui_node_spawn(ecs::EcsWorld *world, const UiComponents &ids, const Node &node, Parent parent,
                             ecs::EcsEntity *out) {
    if (!out)
        return ecs::ECS_INVALID;
    ecs::EcsEntity e{};
    auto s = ecs::ecs_spawn(world, {&ids.node, 1}, &e);
    if (s != ecs::ECS_OK)
        return s;
    if ((s = ecs::ecs_set(world, e, ids.node, &node)) != ecs::ECS_OK ||
        (s = ecs::ecs_set(world, e, ids.parent, &parent)) != ecs::ECS_OK) {
        ecs::ecs_despawn(world, e);
        return s;
    }
    *out = e;
    return ecs::ECS_OK;
}
static uint32_t hash_entity(ecs::EcsEntity e, uint32_t mask) {
    uint64_t x = (uint64_t(e.generation) << 32) | e.index;
    x ^= x >> 30;
    x *= UINT64_C(0xbf58476d1ce4e5b9);
    x ^= x >> 27;
    x *= UINT64_C(0x94d049bb133111eb);
    x ^= x >> 31;
    return uint32_t(x) & mask;
}
static uint32_t find(UiTree *t, ecs::EcsEntity e) {
    uint32_t i = hash_entity(e, t->hash_capacity - 1);
    while (t->hash[i]) {
        uint32_t n = t->hash[i] - 1;
        if (tree_detail::same(t->records[n].entity, e))
            return n;
        i = (i + 1) & (t->hash_capacity - 1);
    }
    return none;
}
static void insert(UiTree *t, uint32_t n) {
    uint32_t i = hash_entity(t->records[n].entity, t->hash_capacity - 1);
    while (t->hash[i])
        i = (i + 1) & (t->hash_capacity - 1);
    t->hash[i] = n + 1;
}
static bool less(const UiTree *t, uint32_t a, uint32_t b) {
    const auto &x = t->records[a], &y = t->records[b];
    if (x.parent != y.parent)
        return x.parent == none || (y.parent != none && x.parent < y.parent);
    if (x.order != y.order)
        return x.order < y.order;
    return x.entity.index < y.entity.index;
}
// In-place heapsort (libc qsort may allocate scratch memory).
static void sift(UiTree *t, uint32_t n, uint32_t root) {
    for (;;) {
        uint64_t wide = uint64_t(root) * 2 + 1;
        if (wide >= n)
            return;
        uint32_t child = uint32_t(wide);
        if (child + 1 < n && less(t, t->sorted[child], t->sorted[child + 1]))
            ++child;
        if (!less(t, t->sorted[root], t->sorted[child]))
            return;
        uint32_t v = t->sorted[root];
        t->sorted[root] = t->sorted[child];
        t->sorted[child] = v;
        root = child;
    }
}
static void sort(UiTree *t) {
    bool ordered = true;
    for (uint32_t i = 1; i < t->count; ++i)
        if (less(t, t->sorted[i], t->sorted[i - 1])) {
            ordered = false;
            break;
        }
    if (ordered)
        return;
    for (uint32_t i = t->count / 2; i > 0; --i)
        sift(t, t->count, i - 1);
    for (uint32_t i = t->count; i > 1; --i) {
        uint32_t v = t->sorted[0];
        t->sorted[0] = t->sorted[i - 1];
        t->sorted[i - 1] = v;
        sift(t, i - 1, 0);
    }
}
TreeStatus ui_tree_layout(UiTree *t, ecs::EcsWorld *world, const UiComponents &ids, ui::UiRect viewport) {
    if (!t)
        return TREE_INVALID;
    t->valid = false;
    if (!world || !tree_detail::valid_rect(viewport) || viewport.width <= 0 || viewport.height <= 0)
        return TREE_INVALID;
    if (t->world != world)
        t->active = {};
    t->world = world;
    t->ids = ids;
    t->viewport = viewport;
    t->count = 0;
    t->root_first = t->root_last = none;
    memset(t->hash, 0, size_t(t->hash_capacity) * sizeof(uint32_t));
    ecs::EcsQuery q{};
    if (ecs::ecs_query_begin(world, {&ids.node, 1}, {}, &q) != ecs::ECS_OK)
        return TREE_INVALID;
    t->version = q.version;
    ecs::EcsBatch b{};
    ecs::EcsStatus result;
    while ((result = ecs::ecs_query_next(&q, &b)) == ecs::ECS_OK) {
        size_t stride = 0;
        auto *nodes = static_cast<Node *>(ecs::ecs_batch_column(&b, ids.node, &stride));
        if (!nodes || stride != sizeof(Node))
            return TREE_INVALID;
        for (uint32_t i = 0; i < b.count; ++i) {
            if (t->count == t->config.max_nodes)
                return TREE_LIMIT;
            uint32_t n = t->count++;
            auto e = b.entities[i];
            auto *computed = static_cast<ComputedNode *>(ecs::ecs_get(world, e, ids.computed));
            if (!computed)
                return TREE_INVALID;
            auto &r = t->records[n];
            r = {};
            r.entity = e;
            r.node = nodes + i;
            r.published = computed;
            r.first = r.last = r.next = r.parent = none;
            r.visible = true;
            r.grid = static_cast<const GridTemplate *>(ecs::ecs_get_const(world, e, ids.grid));
            r.placement = static_cast<const GridPlacement *>(ecs::ecs_get_const(world, e, ids.placement));
            r.scroll = static_cast<const ScrollPosition *>(ecs::ecs_get_const(world, e, ids.scroll));
            if (auto *v = static_cast<const Visibility *>(ecs::ecs_get_const(world, e, ids.visibility)))
                r.visible = v->visible;
            t->sorted[n] = n;
            insert(t, n);
        }
    }
    if (result != ecs::ECS_END)
        return TREE_STALE;
    for (uint32_t i = 0; i < t->count; ++i) {
        auto &r = t->records[i];
        if (auto *p = static_cast<const Parent *>(ecs::ecs_get_const(world, r.entity, ids.parent))) {
            r.order = p->order;
            if (p->entity.generation) {
                r.parent = find(t, p->entity);
                if (r.parent == none)
                    return TREE_INVALID;
                if (r.parent == i)
                    return TREE_CYCLE;
            }
        }
    }
    sort(t);
    for (uint32_t i = 0; i < t->count; ++i) {
        uint32_t n = t->sorted[i];
        auto &r = t->records[n];
        uint32_t *first = &t->root_first, *last = &t->root_last;
        if (r.parent != none) {
            first = &t->records[r.parent].first;
            last = &t->records[r.parent].last;
        }
        if (*last != none)
            t->records[*last].next = n;
        else
            *first = n;
        *last = n;
    }
    uint32_t seen = 0, node = t->root_first;
    while (node != none) {
        if (seen == t->count)
            return TREE_CYCLE;
        t->preorder[seen++] = node;
        auto &r = t->records[node];
        if (r.first != none) {
            node = r.first;
            continue;
        }
        while (node != none && t->records[node].next == none)
            node = t->records[node].parent;
        if (node != none)
            node = t->records[node].next;
    }
    if (seen != t->count)
        return TREE_CYCLE;
    auto status = tree_detail::layout(t);
    if (status != TREE_OK)
        return status;
    for (uint32_t i = 0; i < t->count; ++i)
        *t->records[i].published = t->records[i].computed;
    t->valid = true;
    return TREE_OK;
}
} // namespace veingine::ui
