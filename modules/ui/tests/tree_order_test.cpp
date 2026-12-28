#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ui/tree.hpp"
#include "veingine/ui/draw.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace {
namespace e = veingine::ecs;
namespace u = veingine::ui;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "tree order:%d: %s\n", __LINE__, #x); exit(1); } } while (0)
struct Child { e::EcsEntity entity; uint32_t group; int32_t order; };
int child_order(const void *av, const void *bv) {
    const auto &a = *static_cast<const Child *>(av), &b = *static_cast<const Child *>(bv);
    if (a.group != b.group) return a.group < b.group ? -1 : 1;
    if (a.order != b.order) return a.order < b.order ? -1 : 1;
    return (a.entity.index > b.entity.index) - (a.entity.index < b.entity.index);
}
int times(const void *av, const void *bv) {
    const double a = *static_cast<const double *>(av), b = *static_cast<const double *>(bv);
    return (a > b) - (a < b);
}
uint64_t digest(uint64_t h, const void *bytes, size_t n) {
    const auto *p = static_cast<const uint8_t *>(bytes);
    while (n--) { h ^= *p++; h *= UINT64_C(0x100000001b3); }
    return h;
}
e::EcsEntity spawn(e::EcsWorld *w, const u::UiComponents &ids, const u::Node &n, u::Parent p = {}) {
    e::EcsEntity entity{};
    CHECK(u::ui_node_spawn(w, ids, n, p, &entity) == e::ECS_OK);
    return entity;
}
void fixture(const char *label, uint32_t groups, uint32_t per, bool shuffled, bool mixed, bool bench) {
    const uint32_t count = groups * per, nodes = count + groups + 1;
    auto *w = e::ecs_create({nodes, u::ui_component_count() + 1, 16});
    auto *t = u::ui_tree_create({nodes, 4, 0});
    auto *ctx = u::ui_create({count * 6, 32, 4, 1, {}});
    auto *parents = static_cast<e::EcsEntity *>(malloc(size_t(groups) * sizeof(e::EcsEntity)));
    auto *children = static_cast<Child *>(malloc(size_t(count) * sizeof(Child)));
    u::UiComponents ids{};
    e::EcsComponent marker{};
    CHECK(w && t && ctx && parents && children && u::ui_register_components(w, &ids) == e::ECS_OK &&
          e::ecs_register(w, {sizeof(uint8_t), alignof(uint8_t), e::ECS_ARCHETYPE}, &marker) == e::ECS_OK);
    const u::UiRect viewport{0, 0, 100, float(count)};
    u::Node root{};
    root.width = u::px(viewport.width); root.height = u::px(viewport.height);
    root.flex_direction = u::FlexDirection::Column;
    const auto r = spawn(w, ids, root);
    u::Node panel = root;
    panel.height = u::px(float(per)); panel.flex_shrink = 0;
    for (uint32_t group = 0; group < groups; ++group)
        parents[group] = groups == 1 ? r : spawn(w, ids, panel, {r, int32_t(group)});
    u::Node n{};
    n.height = u::px(1); n.flex_shrink = 0;
    uint32_t next = 0;
    // Interleave parents in the actual ECS insertion order. Marker moves
    // selected records into another archetype; authored ties are intentional.
    for (uint32_t row = 0; row < per; ++row) for (uint32_t group = 0; group < groups; ++group) {
        const int32_t order = shuffled ? int32_t(((row * 37 + group * 17) % per) / 3) - int32_t(per / 6) : int32_t(row);
        const auto entity = spawn(w, ids, n, {parents[group], order});
        children[next++] = {entity, group, order};
        const u::BackgroundColor bg{{float(entity.index % 251) / 250, float(row % 17) / 16, .5f, 1}};
        CHECK(e::ecs_add(w, entity, ids.background, &bg) == e::ECS_OK);
        if (mixed && (row + group) % 7 == 0) {
            const uint8_t value = 1;
            CHECK(e::ecs_add(w, entity, marker, &value) == e::ECS_OK);
        }
    }
    qsort(children, count, sizeof(Child), child_order);
    const u::Interaction interaction{};
    CHECK(e::ecs_add(w, children[0].entity, ids.interaction, &interaction) == e::ECS_OK);
    constexpr uint32_t samples = 51;
    double elapsed[samples]{};
    const auto memory = u::ui_tree_stats(t).allocated_bytes, ecs_bytes = e::ecs_stats(w).allocated_bytes;
    const uint32_t runs = bench ? samples + 5 : 1;
    for (uint32_t i = 0; i < runs; ++i) {
        const auto start = clock();
        CHECK(u::ui_tree_layout(t, w, ids, viewport) == u::TREE_OK);
        const auto end = clock();
        if (bench && i >= 5) elapsed[i - 5] = double(end - start) * 1000 / double(CLOCKS_PER_SEC);
    }
    uint64_t hash = UINT64_C(0xcbf29ce484222325);
    for (uint32_t i = 0; i < count; ++i) {
        const auto *c = static_cast<const u::ComputedNode *>(e::ecs_get_const(w, children[i].entity, ids.computed));
        CHECK(c && c->rect.x == 0 && c->rect.y == float(i) && c->rect.width == 100 && c->rect.height == 1);
        hash = digest(hash, &c->rect, sizeof(c->rect));
    }
    // Real hit and draw path must preserve the order established by layout.
    u::UiTreeRoute route{};
    CHECK(u::ui_tree_interact(t, {{1, .5f}, 0, true, true, false, 0, nullptr, 0}, &route) == u::TREE_OK &&
          route.pointer_consumed &&
          static_cast<const u::Interaction *>(e::ecs_get_const(w, children[0].entity, ids.interaction))->pressed);
    CHECK(u::ui_begin(ctx, viewport, {}) == u::UI_OK && u::ui_tree_draw(t, ctx) == u::TREE_OK &&
          u::ui_end(ctx) == u::UI_OK);
    u::UiDrawData draw{};
    CHECK(u::ui_draw_data(ctx, &draw) == u::UI_OK && draw.vertex_count == count * 6 && draw.command_count == 1);
    for (uint32_t i = 0; i < count; ++i) {
        const auto *color = static_cast<const u::BackgroundColor *>(
            e::ecs_get_const(w, children[i].entity, ids.background));
        const auto &v = draw.vertices[i * 6];
        CHECK(color && v.position[0] == 0 && v.position[1] == float(i) &&
              v.color[0] == color->color.r && v.color[1] == color->color.g &&
              v.color[2] == color->color.b && v.color[3] == color->color.a);
    }
    hash = digest(hash, draw.vertices, size_t(draw.vertex_count) * sizeof(u::UiVertex));
    hash = digest(hash, draw.commands, size_t(draw.command_count) * sizeof(u::UiCommand));
    CHECK(memory == u::ui_tree_stats(t).allocated_bytes && ecs_bytes == e::ecs_stats(w).allocated_bytes);
    qsort(elapsed, samples, sizeof(double), times);
    printf("%s %u groups %u children: layout %.6f/%.6fms p50/p95, scratch %zu ECS %zu vertices %u digest %016llx\n",
           label, groups, count, elapsed[samples / 2], elapsed[48], memory, ecs_bytes, draw.vertex_count,
           static_cast<unsigned long long>(hash));
    free(children); free(parents); u::ui_destroy(ctx); u::ui_tree_destroy(t); e::ecs_destroy(w);
}
void root_order() {
    auto *w = e::ecs_create({8, u::ui_component_count(), 8});
    auto *tree = u::ui_tree_create({8, 4, 0});
    u::UiComponents ids{};
    CHECK(w && tree && u::ui_register_components(w, &ids) == e::ECS_OK);
    u::Node n{};
    n.width = u::px(30); n.height = u::px(30); n.position_type = u::PositionType::Absolute;
    const auto a = spawn(w, ids, n, {{}, 9}), b = spawn(w, ids, n, {{}, -9});
    // Root order and a second sibling group are interleaved by insertion.
    spawn(w, ids, n, {a, 2}); spawn(w, ids, n, {b, 1});
    spawn(w, ids, n, {a, -2}); spawn(w, ids, n, {b, -1});
    const u::Interaction in{};
    CHECK(e::ecs_add(w, a, ids.interaction, &in) == e::ECS_OK &&
          e::ecs_add(w, b, ids.interaction, &in) == e::ECS_OK);
    const auto pressed = [&](e::EcsEntity entity) {
        const auto *v = static_cast<const u::Interaction *>(e::ecs_get_const(w, entity, ids.interaction));
        return v && v->pressed;
    };
    CHECK(u::ui_tree_layout(tree, w, ids, {0, 0, 60, 60}) == u::TREE_OK &&
          u::ui_tree_interact(tree, {{1, 1}, 0, true, true, false, 0, nullptr, 0}) == u::TREE_OK &&
          pressed(a) && !pressed(b));
    CHECK(u::ui_tree_interact(tree, {{1, 1}, 0, false, false, true, 0, nullptr, 0}) == u::TREE_OK);
    const u::Parent move{{}, -10};
    CHECK(e::ecs_set(w,a,ids.parent,&move)==e::ECS_OK &&
          u::ui_tree_layout(tree, w, ids, {0, 0, 60, 60}) == u::TREE_OK &&
          u::ui_tree_interact(tree, {{1, 1}, 0, true, true, false, 0, nullptr, 0}) == u::TREE_OK &&
          pressed(b) && !pressed(a));
    u::ui_tree_destroy(tree); e::ecs_destroy(w);
}

}
int main(int argc, char **argv) {
    const bool bench = argc == 2 && !strcmp(argv[1], "--benchmark");
    CHECK(argc == 1 || bench);
    root_order();
    fixture("ordered", 1, bench ? 10000 : 31, false, false, bench);
    fixture("flat", 1, bench ? 10000 : 257, true, true, bench);
    fixture("groups", bench ? 128 : 7, bench ? 80 : 17, true, true, bench);
    fixture("small-groups", bench ? 2048 : 13, 5, true, true, bench);
}
