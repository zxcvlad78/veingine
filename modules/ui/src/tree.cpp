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
    const size_t words_per_row = (size_t(cfg.max_grid_tracks) - 1) / 64 + 1;
    if (words_per_row > SIZE_MAX / cfg.max_grid_tracks)
        return nullptr;
    size_t words = words_per_row * cfg.max_grid_tracks;
    if (!account(n, cfg.max_nodes, sizeof(Record) + 2 * sizeof(uint32_t)) || !account(n, cap, sizeof(uint32_t)) ||
        !account(n, tracks, 4 * sizeof(float)) || !account(n, words, sizeof(uint64_t)))
        return nullptr;
    auto *t = static_cast<UiTree *>(calloc(1, sizeof(UiTree)));
    if (!t)
        return nullptr;
    t->config = cfg;
    t->hash_capacity = cap;
    t->bytes = n;
    t->records = static_cast<Record *>(malloc(size_t(cfg.max_nodes) * sizeof(Record)));
    t->hash = static_cast<uint32_t *>(malloc(size_t(cap) * sizeof(uint32_t)));
    t->preorder = static_cast<uint32_t *>(malloc(size_t(cfg.max_nodes) * sizeof(uint32_t)));
    t->paint = static_cast<uint32_t *>(malloc(size_t(cfg.max_nodes) * sizeof(uint32_t)));
    t->columns = static_cast<float *>(malloc(tracks * sizeof(float)));
    t->rows = static_cast<float *>(malloc(tracks * sizeof(float)));
    t->column_offsets = static_cast<float *>(malloc(tracks * sizeof(float)));
    t->row_offsets = static_cast<float *>(malloc(tracks * sizeof(float)));
    t->occupied = static_cast<uint64_t *>(malloc(words * sizeof(uint64_t)));
    if (!t->records || !t->hash || !t->preorder || !t->paint || !t->columns || !t->rows || !t->column_offsets ||
        !t->row_offsets || !t->occupied) {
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
    free(t->preorder);
    free(t->paint);
    free(t->columns);
    free(t->rows);
    free(t->column_offsets);
    free(t->row_offsets);
    free(t->occupied);
    free(t);
}
UiTreeStats ui_tree_stats(const UiTree *t) { return t ? UiTreeStats{t->count, t->bytes} : UiTreeStats{}; }
struct ComponentBinding {
    ecs::EcsComponent UiComponents::*member;
    ecs::EcsComponentDesc desc;
};
static constexpr ComponentBinding bindings[] = {
    {&UiComponents::node, {sizeof(Node), alignof(Node), ecs::ECS_ARCHETYPE}},
    {&UiComponents::computed, {sizeof(ComputedNode), alignof(ComputedNode), ecs::ECS_ARCHETYPE}},
    {&UiComponents::parent, {sizeof(Parent), alignof(Parent), ecs::ECS_ARCHETYPE}},
    {&UiComponents::background, {sizeof(BackgroundColor), alignof(BackgroundColor), ecs::ECS_SPARSE}},
    {&UiComponents::border, {sizeof(BorderColor), alignof(BorderColor), ecs::ECS_SPARSE}},
    {&UiComponents::radius, {sizeof(BorderRadius), alignof(BorderRadius), ecs::ECS_SPARSE}},
    {&UiComponents::text, {sizeof(Text), alignof(Text), ecs::ECS_SPARSE}},
    {&UiComponents::text_font, {sizeof(TextFont), alignof(TextFont), ecs::ECS_SPARSE}},
    {&UiComponents::text_color, {sizeof(TextColor), alignof(TextColor), ecs::ECS_SPARSE}},
    {&UiComponents::text_layout, {sizeof(TextLayout), alignof(TextLayout), ecs::ECS_SPARSE}},
    {&UiComponents::image, {sizeof(ImageNode), alignof(ImageNode), ecs::ECS_SPARSE}},
    {&UiComponents::visibility, {sizeof(Visibility), alignof(Visibility), ecs::ECS_SPARSE}},
    {&UiComponents::scroll, {sizeof(ScrollPosition), alignof(ScrollPosition), ecs::ECS_SPARSE}},
    {&UiComponents::interaction, {sizeof(Interaction), alignof(Interaction), ecs::ECS_SPARSE}},
    {&UiComponents::grid, {sizeof(GridTemplate), alignof(GridTemplate), ecs::ECS_SPARSE}},
    {&UiComponents::placement, {sizeof(GridPlacement), alignof(GridPlacement), ecs::ECS_SPARSE}},
    {&UiComponents::focus, {sizeof(FocusTarget), alignof(FocusTarget), ecs::ECS_SPARSE}},
    {&UiComponents::popup, {sizeof(Popup), alignof(Popup), ecs::ECS_SPARSE}},
};
static bool ids_valid(const ecs::EcsWorld *w, const UiComponents &ids) {
    for (size_t i = 0; i < sizeof(bindings) / sizeof(bindings[0]); ++i) {
        const auto &binding = bindings[i];
        ecs::EcsComponent id = ids.*binding.member;
        if (!ecs::ecs_component_matches(w, id, binding.desc))
            return false;
        for (size_t j = 0; j < i; ++j)
            if (id == ids.*bindings[j].member)
                return false;
    }
    return true;
}
// Requirement indices derive from the same binding descriptors, never a
// second independently maintained ordering.
static constexpr uint32_t binding_index(ecs::EcsComponent UiComponents::*member){
    for(uint32_t i=0;i<sizeof(bindings)/sizeof(*bindings);++i)if(bindings[i].member==member)return i;
    return UINT32_MAX;
}
uint32_t ui_component_count(){return sizeof(bindings)/sizeof(*bindings);}
ecs::EcsStatus ui_register_components(ecs::EcsWorld *world, UiComponents *out) {
    if (!world || !out)return ecs::ECS_INVALID;
    constexpr uint32_t n=sizeof(bindings)/sizeof(*bindings);
    constexpr uint32_t node=binding_index(&UiComponents::node),computed=binding_index(&UiComponents::computed),parent=binding_index(&UiComponents::parent);
    static_assert(node<n&&computed<n&&parent<n);
    ecs::EcsComponentDesc descs[n]{};
    for(uint32_t i=0;i<n;++i)descs[i]=bindings[i].desc;
    const ecs::EcsBundleRequirement reqs[]{{node,computed,true,nullptr},{node,parent,true,nullptr}};
    ecs::EcsComponent registered[n]{};
    const auto status=ecs::ecs_register_bundle(world,descs,n,reqs,sizeof(reqs)/sizeof(*reqs),registered);
    if(status!=ecs::ECS_OK)return status;
    UiComponents ids{};
    for(uint32_t i=0;i<n;++i)ids.*bindings[i].member=registered[i];
    *out=ids;return ecs::ECS_OK;
}
ecs::EcsStatus ui_node_spawn(ecs::EcsWorld *world, const UiComponents &ids, const Node &node, Parent parent,
                             ecs::EcsEntity *out) {
    if (!world || !out || !ids_valid(world, ids))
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
uint32_t tree_detail::record_index(const UiTree *t, ecs::EcsEntity e) {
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
        if (child + 1 < n && less(t, t->preorder[child], t->preorder[child + 1]))
            ++child;
        if (!less(t, t->preorder[root], t->preorder[child]))
            return;
        uint32_t v = t->preorder[root];
        t->preorder[root] = t->preorder[child];
        t->preorder[child] = v;
        root = child;
    }
}
static void sort(UiTree *t) {
    bool ordered = true;
    for (uint32_t i = 1; i < t->count; ++i)
        if (less(t, t->preorder[i], t->preorder[i - 1])) {
            ordered = false;
            break;
        }
    if (ordered)
        return;
    for (uint32_t i = t->count / 2; i > 0; --i)
        sift(t, t->count, i - 1);
    for (uint32_t i = t->count; i > 1; --i) {
        uint32_t v = t->preorder[0];
        t->preorder[0] = t->preorder[i - 1];
        t->preorder[i - 1] = v;
        sift(t, i - 1, 0);
    }
}
namespace tree_detail {
bool within(const UiTree *t,uint32_t node,uint32_t root){return root==none||(node!=none&&t->records[node].pre>=t->records[root].pre&&t->records[node].pre<t->records[root].subtree_end);}
// Linear stable paint grouping. Each popup is an overlay layer, and ordinary
// descendants keep their native preorder within that layer. The active modal
// subtree is painted last; input traverses the identical order in reverse.
void refresh_paint(UiTree *t){
    t->modal=none;
    if(!t->popup_count){memcpy(t->paint,t->preorder,size_t(t->count)*sizeof(uint32_t));return;}
    uint32_t normal_first=none,normal_last=none;
    for(uint32_t i=0;i<t->count;++i){auto &r=t->records[t->preorder[i]];
        r.pre=i;r.subtree_end=i+1;r.paint_first=r.paint_last=r.paint_next=none;
        r.scope=r.popup?t->preorder[i]:(r.parent==none?none:t->records[r.parent].scope);
        if(r.popup&&r.popup->modal&&r.computed.visible&&r.computed.laid_out)t->modal=t->preorder[i];
        uint32_t *first=&normal_first,*last=&normal_last;
        if(r.scope!=none){first=&t->records[r.scope].paint_first;last=&t->records[r.scope].paint_last;}
        if(*last!=none)t->records[*last].paint_next=t->preorder[i];else *first=t->preorder[i];
        *last=t->preorder[i];
    }
    for(uint32_t i=t->count;i>0;--i){const auto &r=t->records[t->preorder[i-1]];
        if(r.parent!=none&&t->records[r.parent].subtree_end<r.subtree_end)t->records[r.parent].subtree_end=r.subtree_end;}
    uint32_t count=0;auto append=[&](uint32_t node){while(node!=none){t->paint[count++]=node;node=t->records[node].paint_next;}};
    append(normal_first);
    for(uint32_t pass=0;pass<2;++pass)for(uint32_t i=0;i<t->count;++i){const uint32_t n=t->preorder[i];const auto &r=t->records[n];
        const bool front=t->modal!=none&&within(t,n,t->modal);
        if(r.popup&&front==(pass==1))append(r.paint_first);}
}
} // namespace tree_detail
TreeStatus ui_tree_layout(UiTree *t, ecs::EcsWorld *world, const UiComponents &ids, ui::UiRect viewport) {
    if (!t)
        return TREE_INVALID;
    t->valid = false;
    if (!world || !ids_valid(world, ids) || !detail::rect_valid(viewport) || viewport.width <= 0 ||
        viewport.height <= 0)
        return TREE_INVALID;
    if (t->world != world) {
        t->active = t->focused = {};
        t->pointer_down = t->suppress_pointer = false;
    }
    t->world = world;
    t->ids = ids;
    t->viewport = viewport;
    t->count = t->popup_count = 0;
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
        const auto *nodes = static_cast<const Node *>(ecs::ecs_batch_column_const(&b, ids.node, &stride));
        if (!nodes || stride != sizeof(Node))
            return TREE_INVALID;
        auto *computed = static_cast<ComputedNode *>(ecs::ecs_batch_column(&b, ids.computed, &stride));
        if (!computed || stride != sizeof(ComputedNode))
            return TREE_INVALID;
        const auto *parents = static_cast<const Parent *>(ecs::ecs_batch_column_const(&b, ids.parent, &stride));
        if (!parents || stride != sizeof(Parent))
            return TREE_INVALID;
        for (uint32_t i = 0; i < b.count; ++i) {
            if (t->count == t->config.max_nodes)
                return TREE_LIMIT;
            uint32_t n = t->count++;
            auto e = b.entities[i];
            auto &r = t->records[n];
            r = {};
            r.entity = e;
            r.node = nodes + i;
            r.published = computed + i;
            r.parent_entity = parents[i].entity;
            r.order = parents[i].order;
            r.first = r.last = r.next = r.parent = none;
            r.visible = true;
            r.grid = static_cast<const GridTemplate *>(ecs::ecs_get_const(world, e, ids.grid));
            r.placement = static_cast<const GridPlacement *>(ecs::ecs_get_const(world, e, ids.placement));
            r.scroll = static_cast<ScrollPosition *>(ecs::ecs_get(world, e, ids.scroll));
            r.interaction=static_cast<Interaction *>(ecs::ecs_get(world,e,ids.interaction));
            if (auto *v = static_cast<const Visibility *>(ecs::ecs_get_const(world, e, ids.visibility)))
                r.visible = v->visible;
            r.focus=static_cast<const FocusTarget *>(ecs::ecs_get_const(world,e,ids.focus));
            r.popup=static_cast<Popup *>(ecs::ecs_get(world,e,ids.popup));
            if(r.popup){
                ++t->popup_count;
                if(r.node->position_type!=PositionType::Absolute)return TREE_INVALID;
                r.visible=r.visible&&r.popup->open;
            }
            t->preorder[n] = n;
            insert(t, n);
        }
    }
    if (result != ecs::ECS_END)
        return TREE_STALE;
    for (uint32_t i = 0; i < t->count; ++i) {
        auto &r = t->records[i];
        if (r.parent_entity.generation) {
            r.parent = tree_detail::record_index(t, r.parent_entity);
            if (r.parent == none)
                return TREE_INVALID;
            if (r.parent == i)
                return TREE_CYCLE;
        }
    }
    sort(t);
    for (uint32_t i = 0; i < t->count; ++i) {
        uint32_t n = t->preorder[i];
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
    tree_detail::refresh_paint(t);
    tree_detail::validate_focus(t);
    return TREE_OK;
}
} // namespace veingine::ui
