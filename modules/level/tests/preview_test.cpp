#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/level/preview.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace lv = veingine::level;
namespace sc = veingine::scene;
namespace ecs = veingine::ecs;
static void check(bool valid, const char *why) {
    if (!valid) {
        fprintf(stderr, "level preview: %s\n", why);
        exit(1);
    }
}
static sc::GlobalTransform global(lv::Document *doc, lv::ObjectId id) {
    ecs::EcsEntity entity{};
    check(lv::document_entity(doc, id, &entity), "entity");
    const auto *value = static_cast<const sc::GlobalTransform *>(
        ecs::ecs_get_const(lv::document_world(doc), entity, lv::document_scene(doc).global));
    check(value, "global");
    return *value;
}
static bool same(sc::GlobalTransform a, sc::GlobalTransform b) { return memcmp(&a, &b, sizeof(a)) == 0; }
struct Context {
    lv::Document *doc;
    lv::ObjectId selected, child, unrelated;
    lv::Preview *preview;
    uint64_t revision;
    sc::GlobalTransform unrelated_original;
    sc::Transform selected_original, child_original;
    unsigned visits;
    bool return_value;
};
static bool visit(void *user) {
    auto &c = *static_cast<Context *>(user);
    ++c.visits;
    const auto parent = global(c.doc, c.selected);
    const auto child = global(c.doc, c.child);
    // Outer parent has translation 5 and x scale 2. Selected local preview
    // x=4 => world x=13; child local x=3 => world x=19.
    check(parent.matrix.values[12] == 13 && child.matrix.values[12] == 19,
          "parent-first candidate composed correctly");
    check(same(global(c.doc, c.unrelated), c.unrelated_original), "unrelated object unchanged");
    lv::Object a{}, b{};
    check(lv::document_revision(c.doc) == c.revision && lv::document_get(c.doc, c.selected, &a) &&
              lv::document_get(c.doc, c.child, &b) &&
              memcmp(&a.transform, &c.selected_original, sizeof(a.transform)) == 0 &&
              memcmp(&b.transform, &c.child_original, sizeof(b.transform)) == 0,
          "authored transform and revision unchanged inside callback");
    check(!lv::preview_begin(c.preview, c.doc, c.selected) &&
              lv::preview_apply(c.preview, c.doc, a.transform, visit, &c) == lv::PreviewResult::unavailable,
          "reentrant calls rejected without touching active scope");
    auto proposed = a;
    proposed.transform.translation.x = 100;
    lv::ObjectId unused = 42;
    ecs::EcsEntity existing{};
    check(lv::document_entity(c.doc, c.child, &existing) && !lv::document_edit(c.doc, proposed) &&
              !lv::document_remove(c.doc, c.child) && !lv::document_add(c.doc, proposed, &unused) &&
              unused == 42 && !lv::document_undo(c.doc) && !lv::document_redo(c.doc) &&
              ecs::ecs_despawn(lv::document_world(c.doc), existing) != ecs::ECS_OK,
          "visitor cannot mutate authored document or ECS structure");
    lv::document_destroy(c.doc);
    check(lv::document_revision(c.doc) == c.revision && same(global(c.doc, c.child), child),
          "document destruction is rejected during preview");
    return c.return_value;
}
int main() {
    auto *doc = lv::document_create(5, 8);
    auto *preview = lv::preview_create(5);
    check(doc && preview && !lv::preview_create(0), "bounded scratch creation");
    lv::Object selected{}, child{}, outer{}, unrelated{};
    strcpy(selected.name, "selected");
    strcpy(child.name, "child");
    strcpy(outer.name, "outer");
    strcpy(unrelated.name, "unrelated");
    selected.transform.translation.x = 1;
    child.transform.translation.x = 3;
    outer.transform.translation.x = 5;
    outer.transform.scale.x = 2;
    lv::ObjectId selected_id{}, child_id{}, outer_id{}, unrelated_id{};
    // The parent is deliberately created later than its child.
    check(lv::document_add(doc, child, &child_id) && lv::document_add(doc, selected, &selected_id) &&
              lv::document_add(doc, outer, &outer_id) && lv::document_add(doc, unrelated, &unrelated_id),
          "add objects");
    check(lv::document_get(doc, selected_id, &selected) && lv::document_get(doc, child_id, &child),
          "read objects");
    selected.parent = outer_id;
    child.parent = selected_id;
    check(lv::document_edit(doc, selected) && lv::document_edit(doc, child), "attach hierarchy");
    const auto selected_before = global(doc, selected_id), child_before = global(doc, child_id);
    Context context{doc,
                    selected_id,
                    child_id,
                    unrelated_id,
                    preview,
                    lv::document_revision(doc),
                    global(doc, unrelated_id),
                    selected.transform,
                    child.transform,
                    0,
                    false};
    auto move = selected.transform;
    move.translation.x = 4;
    check(lv::preview_begin(preview, doc, selected_id), "capture selected subtree");
    check(lv::preview_apply(preview, doc, move, visit, &context) == lv::PreviewResult::visitor_failed &&
              context.visits == 1 && same(global(doc, selected_id), selected_before) &&
              same(global(doc, child_id), child_before),
          "failed visitor restores original globals");
    context.return_value = true;
    check(ecs::ecs_lock_structure(lv::document_world(doc)), "external structure barrier");
    check(lv::preview_apply(preview, doc, move, visit, &context) == lv::PreviewResult::unavailable &&
              context.visits == 1 && same(global(doc, selected_id), selected_before),
          "preview never publishes into a locked world");
    ecs::ecs_unlock_structure(lv::document_world(doc));
    check(lv::preview_apply(preview, doc, move, visit, &context) == lv::PreviewResult::completed &&
              context.visits == 2 && same(global(doc, selected_id), selected_before) &&
              same(global(doc, child_id), child_before) && lv::document_revision(doc) == context.revision,
          "successful repeated visitor restores original globals");
    auto singular = move;
    singular.scale.x = 0;
    check(lv::preview_apply(preview, doc, singular, visit, &context) == lv::PreviewResult::unavailable &&
              context.visits == 2 && same(global(doc, selected_id), selected_before),
          "unsafe candidate does not call visitor or publish data");
    check(lv::document_undo(doc) &&
              lv::preview_apply(preview, doc, move, visit, &context) == lv::PreviewResult::unavailable &&
              context.visits == 2,
          "stale snapshot rejected after document edit");
    lv::preview_destroy(preview);
    lv::document_destroy(doc);
    puts("Level scoped preview: hierarchy, reentrancy, failed/successful callback restoration, stale "
         "snapshot");
}
