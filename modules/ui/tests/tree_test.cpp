#include "word_edit_fixture.hpp"
#include "clipboard_fixture.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/ui/tree.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
using namespace veingine::ecs;
using namespace veingine::ui;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "UI ECS: %s\n", label);
        exit(1);
    }
}
static bool near(float a, float b) { return fabsf(a - b) < .001f; }
static bool rect(UiRect r, float x, float y, float w, float h) {
    return near(r.x, x) && near(r.y, y) && near(r.width, w) && near(r.height, h);
}
static EcsEntity spawn(EcsWorld *w, const UiComponents &ids, Node n, Parent p = {}) {
    EcsEntity e{};
    check(ui_node_spawn(w, ids, n, p, &e) == ECS_OK, "spawn Node");
    return e;
}
static ComputedNode computed(EcsWorld *w, const UiComponents &ids, EcsEntity e) {
    auto *c = static_cast<ComputedNode *>(ecs_get(w, e, ids.computed));
    check(c, "computed component");
    return *c;
}
static void registry_capacity(){
    const uint32_t needed=ui_component_count();
    auto *w=ecs_create({8,needed+1,8});
    UiComponents ids{};
    EcsComponent intent{};
    check(w&&needed>0&&ui_register_components(w,&ids)==ECS_OK&&ecs_stats(w).components==needed&&
          ecs_register(w,{sizeof(uint8_t),alignof(uint8_t),ECS_SPARSE},&intent)==ECS_OK&&
          ecs_stats(w).components==needed+1,"exact retained UI registry plus app intent");
    ecs_destroy(w);
}
static void retained_frame(){
    auto *w=ecs_create({8,ui_component_count(),8});UiComponents ids{};
    auto *t=ui_tree_create({8,4,0});auto *ctx=ui_create({4096,16,8,1,{}});
    check(w&&t&&ctx&&ui_register_components(w,&ids)==ECS_OK,"frame registry");
    Node panel{};panel.width=px(60);panel.height=px(40);panel.padding=all(px(8));
    panel.overflow_x=panel.overflow_y=Overflow::Clip;
    auto r=spawn(w,ids,panel);
    Frame f{};f.texture=2;f.border=4;
    check(ecs_add(w,r,ids.frame,&f)==ECS_OK,"attach frame");
    Node child{};child.width=px(80);child.height=px(30);child.flex_shrink=0;
    auto b=spawn(w,ids,child,{r,0});
    Interaction hit{};check(ecs_add(w,b,ids.interaction,&hit)==ECS_OK,"pickable child");
    check(ui_tree_layout(t,w,ids,{0,0,100,100})==TREE_OK,"frame independent layout");
    check(rect(computed(w,ids,r).content,8,8,44,24),"frame does not alter content");
    UiInput in{{59,15},0,true,true,false,0,nullptr,0};UiTreeRoute route{};
    check(ui_tree_interact(t,in,&route)==TREE_OK&&!route.pointer_consumed&&
          !static_cast<const Interaction *>(ecs_get_const(w,b,ids.interaction))->pressed,"clipped child cannot hit frame chrome");
    in={{15,15},0,false,false,true,0,nullptr,0};check(ui_tree_interact(t,in)==TREE_OK,"release");
    in={{15,15},0,true,true,false,0,nullptr,0};check(ui_tree_interact(t,in,&route)==TREE_OK&&route.pointer_consumed&&
          static_cast<const Interaction *>(ecs_get_const(w,b,ids.interaction))->pressed,"visible child pick unaffected");
    UiDrawData d{};
    check(ui_begin(ctx,{0,0,100,100},{})==UI_OK&&ui_tree_draw(t,ctx)==TREE_OK&&ui_end(ctx)==UI_OK&&
          ui_draw_data(ctx,&d)==UI_OK&&d.vertex_count>0&&d.vertices[0].position[0]==0&&d.vertices[0].position[1]==0,
          "frame uses border box not content box");
    f.rail_ratio=0;check(ecs_set(w,r,ids.frame,&f)==ECS_OK&&ui_tree_layout(t,w,ids,{0,0,100,100})==TREE_INVALID,
          "invalid authored frame rejected before publishing layout");
    ui_destroy(ctx);ui_tree_destroy(t);ecs_destroy(w);
}
static void sparse_capability_collection() {
    auto *w = ecs_create({16, ui_component_count(), 8});
    UiComponents ids{};
    auto *tree = ui_tree_create({2, 4, 0});
    check(w && tree && ui_register_components(w, &ids) == ECS_OK, "optional pool fixture");
    Node n{};
    n.width = px(25); n.height = px(25); n.position_type = PositionType::Absolute;
    auto first = spawn(w, ids, n);
    n.left = px(40);
    auto second = spawn(w, ids, n);
    const Visibility hidden{false}, visible{true};
    const Interaction pointer{};
    EcsEntity outside[4]{};
    for (auto &e : outside)
        check(ecs_spawn(w, {}, &e) == ECS_OK, "non-UI entity");
    // Sparse path: skip an actual non-node member; node with no member is visible.
    check(ecs_add(w, outside[0], ids.visibility, &hidden) == ECS_OK &&
          ecs_add(w, first, ids.visibility, &hidden) == ECS_OK &&
          ecs_add(w, second, ids.interaction, &pointer) == ECS_OK &&
          ui_tree_layout(tree, w, ids, {0, 0, 100, 100}) == TREE_OK &&
          !computed(w, ids, first).visible && computed(w, ids, second).visible, "dense optional pool");
    // Larger pool: probing tree rows is cheaper than scanning unrelated members.
    for (uint32_t i = 1; i < 4; ++i)
        check(ecs_add(w, outside[i], ids.visibility, &hidden) == ECS_OK, "larger shared pool");
    check(ecs_set(w, first, ids.visibility, &visible) == ECS_OK &&
          ecs_add(w, second, ids.visibility, &hidden) == ECS_OK &&
          ui_tree_layout(tree, w, ids, {0, 0, 100, 100}) == TREE_OK &&
          computed(w, ids, first).visible && !computed(w, ids, second).visible, "larger optional pool");
    // Remove and relocate dense rows. Next layout must rebuild exact pointers.
    check(ecs_remove(w, second, ids.visibility) == ECS_OK &&
          ecs_remove(w, outside[0], ids.visibility) == ECS_OK &&
          ecs_remove(w, outside[1], ids.visibility) == ECS_OK &&
          ecs_remove(w, outside[2], ids.visibility) == ECS_OK &&
          ecs_remove(w, outside[3], ids.visibility) == ECS_OK &&
          ui_tree_layout(tree, w, ids, {0, 0, 100, 100}) == TREE_OK &&
          computed(w, ids, second).visible, "sparse pool relocation");
    UiTreeRoute route{};
    check(ui_tree_interact(tree, {{45, 5}, 0, true, true, false, 0, nullptr, 0}, &route) == TREE_OK &&
          route.pointer_consumed && static_cast<const Interaction *>(ecs_get_const(w, second, ids.interaction))->pressed,
          "actual sparse mutable state");
    // Invalid optional frame on a non-node is outside the tree. The same
    // invalid value on a Node fails before replacing its published geometry.
    Frame invalid{}; invalid.texture = 0;
    check(ecs_add(w, outside[0], ids.frame, &invalid) == ECS_OK &&
          ui_tree_layout(tree, w, ids, {0, 0, 100, 100}) == TREE_OK, "ignore non-node frame");
    const auto old = computed(w, ids, second).rect;
    check(ecs_add(w, second, ids.frame, &invalid) == ECS_OK &&
          ui_tree_layout(tree, w, ids, {0, 0, 200, 200}) == TREE_INVALID &&
          rect(computed(w, ids, second).rect, old.x, old.y, old.width, old.height), "invalid node frame stays atomic");
    check(ecs_remove(w, second, ids.frame) == ECS_OK &&
          ui_tree_layout(tree, w, ids, {0, 0, 100, 100}) == TREE_OK, "optional pool reuse");
    ui_tree_destroy(tree);
    ecs_destroy(w);
}
static void layout_tests() {
    auto *w = ecs_create({100, 64, 16});
    UiComponents ids{};
    check(w && ui_register_components(w, &ids) == ECS_OK, "register");
    auto *t = ui_tree_create({100, 8, 20});
    check(t, "create tree");
    size_t bytes = ui_tree_stats(t).allocated_bytes;
    Node root{};
    root.width = percent(100);
    root.height = percent(100);
    root.padding = all(px(10));
    root.column_gap = px(10);
    auto r = spawn(w, ids, root);
    Node a{};
    a.width = px(20);
    a.height = px(30);
    auto ea = spawn(w, ids, a, {r, 0});
    Node b{};
    b.flex_grow = 1;
    auto eb = spawn(w, ids, b, {r, 1});
    check(ui_tree_layout(t, w, ids, {0, 0, 200, 100}) == TREE_OK, "flex layout");
    check(rect(computed(w, ids, r).content, 10, 10, 180, 80) &&
              rect(computed(w, ids, ea).rect, 10, 10, 20, 30) &&
              rect(computed(w, ids, eb).rect, 40, 10, 150, 80),
          "grow, gap, stretch");
    root.flex_direction = FlexDirection::RowReverse;
    root.align_items = Align::Center;
    check(ecs_set(w, r, ids.node, &root) == ECS_OK && ui_tree_layout(t, w, ids, {0, 0, 200, 100}) == TREE_OK,
          "reverse");
    check(rect(computed(w, ids, ea).rect, 170, 35, 20, 30) && rect(computed(w, ids, eb).rect, 10, 50, 150, 0),
          "reverse and cross center");
    root.flex_direction = FlexDirection::Row;
    root.align_items = Align::Stretch;
    a.width = px(150);
    a.min_width = px(100);
    b.width = px(150);
    b.flex_grow = 0;
    check(ecs_set(w, r, ids.node, &root) == ECS_OK && ecs_set(w, ea, ids.node, &a) == ECS_OK &&
              ecs_set(w, eb, ids.node, &b) == ECS_OK &&
              ui_tree_layout(t, w, ids, {0, 0, 200, 100}) == TREE_OK,
          "shrink with min");
    check(near(computed(w, ids, ea).rect.width, 100) && near(computed(w, ids, eb).rect.width, 70),
          "freeze min then redistribute shrink");
    Node ab{};
    ab.position_type = PositionType::Absolute;
    ab.left = px(5);
    ab.right = px(15);
    ab.top = px(2);
    ab.height = px(8);
    auto ec = spawn(w, ids, ab, {r, 2});
    check(ui_tree_layout(t, w, ids, {0, 0, 200, 100}) == TREE_OK &&
              rect(computed(w, ids, ec).rect, 15, 12, 160, 8),
          "absolute both edges");
    // Data-defined grid, absolute child excluded; place two children, one spanning both rows.
    root.display = Display::Grid;
    root.row_gap = px(5);
    root.column_gap = px(10);
    GridTrack cols[] = {track_px(60), fr(1)}, rows[] = {track_px(25), fr(1)};
    GridTemplate grid{cols, 2, rows, 2};
    GridPlacement ga{0, 0, 1, 1}, gb{1, 0, 1, 2};
    a = {};
    b = {};
    check(ecs_set(w, r, ids.node, &root) == ECS_OK && ecs_add(w, r, ids.grid, &grid) == ECS_OK &&
              ecs_set(w, ea, ids.node, &a) == ECS_OK && ecs_set(w, eb, ids.node, &b) == ECS_OK &&
              ecs_add(w, ea, ids.placement, &ga) == ECS_OK && ecs_add(w, eb, ids.placement, &gb) == ECS_OK,
          "grid data");
    check(ui_tree_layout(t, w, ids, {0, 0, 200, 100}) == TREE_OK &&
              rect(computed(w, ids, ea).rect, 10, 10, 60, 25) &&
              rect(computed(w, ids, eb).rect, 80, 10, 110, 80),
          "grid fr/spanning");
    // Visibility:false still reserves slot. Display:none removes slot/subtree.
    Visibility hidden{false};
    check(ecs_add(w, ea, ids.visibility, &hidden) == ECS_OK &&
              ui_tree_layout(t, w, ids, {0, 0, 200, 100}) == TREE_OK && !computed(w, ids, ea).visible &&
              computed(w, ids, ea).laid_out,
          "visibility still layout");
    a.display = Display::None;
    check(ecs_set(w, ea, ids.node, &a) == ECS_OK && ui_tree_layout(t, w, ids, {0, 0, 200, 100}) == TREE_OK &&
              !computed(w, ids, ea).laid_out,
          "display none");
    // Parent cycle is rejected, old computed results not overwritten.
    Parent cycle{eb, 0};
    check(ecs_set(w, r, ids.parent, &cycle) == ECS_OK &&
              ui_tree_layout(t, w, ids, {0, 0, 200, 100}) == TREE_CYCLE &&
              rect(computed(w, ids, eb).rect, 80, 10, 110, 80),
          "cycle fail no partial publish");
    Parent no_parent{};
    check(ecs_set(w, r, ids.parent, &no_parent) == ECS_OK &&
              ui_tree_layout(t, w, ids, {0, 0, 200, 100}) == TREE_OK,
          "recover tree");
    check(ui_tree_stats(t).allocated_bytes == bytes, "tree scratch bounded");
    ui_tree_destroy(t);
    ecs_destroy(w);
}
static void grid_and_invalid_mapping() {
    auto *w = ecs_create({32, 64, 16});
    UiComponents ids{};
    check(w && ui_register_components(w, &ids) == ECS_OK, "grid registry");
    auto *t = ui_tree_create({32, 128, 1});
    auto *ctx = ui_create({1024, 32, 8, 1, UiStyle{}});
    check(t && ctx, "grid scratch");
    Node root{};
    root.display = Display::Grid;
    GridTrack columns[66], rows[]{track_px(10)};
    for (auto &column : columns)
        column = track_px(1);
    GridTemplate grid{columns, 66, rows, 1};
    auto r = spawn(w, ids, root);
    check(ecs_add(w, r, ids.grid, &grid) == ECS_OK, "grid 66 columns");
    auto a = spawn(w, ids, {}, {r, 0});
    auto b = spawn(w, ids, {}, {r, 1});
    auto c = spawn(w, ids, {}, {r, 2});
    const GridPlacement span{0, 0, 65, 1};
    check(ecs_add(w, a, ids.placement, &span) == ECS_OK &&
              ui_tree_layout(t, w, ids, {0, 0, 66, 10}) == TREE_LIMIT,
          "packed grid full across word boundary");
    check(ecs_despawn(w, c) == ECS_OK && ui_tree_layout(t, w, ids, {0, 0, 66, 10}) == TREE_OK &&
              rect(computed(w, ids, b).rect, 65, 0, 1, 10),
          "auto placement skips occupied second word");
    UiComponents bad = ids;
    bad.computed = ids.parent;
    check(ui_tree_layout(t, w, bad, {0, 0, 66, 10}) == TREE_INVALID, "reject mismatched component layout");
    EcsEntity failed{};
    bad.node = ids.parent;
    check(ui_node_spawn(w, bad, root, {}, &failed) == ECS_INVALID, "reject bad spawn ID without OOB read");
    // A duplicated ID with identical layout must also be rejected.
    bad = ids;
    bad.border = ids.background;
    check(ui_tree_layout(t, w, bad, {0, 0, 66, 10}) == TREE_INVALID, "reject aliased component IDs");
    check(ecs_remove(w, a, ids.parent) == ECS_OK && ui_tree_layout(t, w, ids, {0, 0, 66, 10}) == TREE_INVALID,
          "removed required parent rejected");
    check(ecs_add(w, a, ids.parent, nullptr) == ECS_OK, "restore parent");
    Parent parent{r, 0};
    check(ecs_set(w, a, ids.parent, &parent) == ECS_OK, "restore hierarchy");
    const UiFont font{nullptr, 0, 10, 8, 1, 0};
    const Text text{"x", 1};
    TextFont text_font{&font, 0};
    BackgroundColor bg{{1, 0, 0, 1}};
    check(ecs_add(w, r, ids.background, &bg) == ECS_OK && ecs_add(w, b, ids.text, &text) == ECS_OK &&
              ecs_add(w, b, ids.text_font, &text_font) == ECS_OK &&
              ui_tree_layout(t, w, ids, {0, 0, 66, 10}) == TREE_OK,
          "valid draw layout");
    const auto old_rect = computed(w, ids, b).rect;
    UiFont malformed = font;
    malformed.line_height = 0;
    text_font.font = &malformed;
    check(ecs_set(w, b, ids.text_font, &text_font) == ECS_OK &&
              ui_tree_layout(t, w, ids, {0, 0, 66, 10}) == TREE_INVALID &&
              rect(computed(w, ids, b).rect, old_rect.x, old_rect.y, old_rect.width, old_rect.height),
          "invalid font metrics do not publish zero-size layout");
    text_font.font = &font;
    TextLayout align{static_cast<TextAlign>(255), false};
    check(ecs_set(w, b, ids.text_font, &text_font) == ECS_OK &&
              ecs_add(w, b, ids.text_layout, &align) == ECS_OK &&
              ui_tree_layout(t, w, ids, {0, 0, 66, 10}) == TREE_INVALID,
          "invalid text alignment rejected in layout");
    align.align = TextAlign::Left;
    check(ecs_set(w, b, ids.text_layout, &align) == ECS_OK &&
              ui_tree_layout(t, w, ids, {0, 0, 66, 10}) == TREE_OK,
          "restore valid text layout");
    // Nonstructural mutation makes text invalid after earlier background commands.
    text_font.font = nullptr;
    check(ecs_set(w, b, ids.text_font, &text_font) == ECS_OK && ui_begin(ctx, {0, 0, 66, 10}, {}) == UI_OK &&
              ui_tree_draw(t, ctx) == TREE_DRAW_ERROR && ui_end(ctx) == UI_INVALID,
          "invalid draw poisons frame");
    UiDrawData draw{};
    check(ui_draw_data(ctx, &draw) == UI_INVALID && draw.vertex_count == 0, "no partial tree publication");
    ui_destroy(ctx);
    ui_tree_destroy(t);
    ecs_destroy(w);
}
static void interaction() {
    auto *w = ecs_create({100, 64, 16});
    UiComponents ids{};
    check(w && ui_register_components(w, &ids) == ECS_OK, "register interact");
    auto *t = ui_tree_create({100, 8, 20});
    auto *ctx = ui_create({4096, 128, 8, 1, UiStyle{}});
    check(t && ctx, "create");
    Node root{};
    root.width = px(100);
    root.height = px(50);
    root.flex_direction = FlexDirection::Column;
    root.overflow_y = Overflow::Scroll;
    auto r = spawn(w, ids, root);
    ScrollPosition scroll{};
    check(ecs_add(w, r, ids.scroll, &scroll) == ECS_OK, "scroll");
    Node n{};
    n.width = percent(100);
    n.height = px(40);
    n.flex_shrink = 0;
    auto a = spawn(w, ids, n, {r, 0});
    auto b = spawn(w, ids, n, {r, 1});
    Interaction ia{};
    BackgroundColor red{{1, 0, 0, 1}};
    check(ecs_add(w, a, ids.interaction, &ia) == ECS_OK && ecs_add(w, b, ids.interaction, &ia) == ECS_OK &&
              ecs_add(w, b, ids.background, &red) == ECS_OK,
          "data components");
    check(ui_tree_layout(t, w, ids, {0, 0, 120, 100}) == TREE_OK &&
              near(computed(w, ids, r).max_scroll.y, 30) && computed(w, ids, b).clip.height == 50,
          "scroll range/clip");
    UiInput in{{5, 45}, 0, true, true, false, 0, nullptr, 0};
    check(ui_tree_interact(t, in) == TREE_OK &&
              static_cast<Interaction *>(ecs_get(w, b, ids.interaction))->pressed,
          "pick visible lower child");
    in = {{5, 70}, 0, false, false, true, 0, nullptr, 0};
    check(ui_tree_interact(t, in) == TREE_OK &&
              static_cast<Interaction *>(ecs_get(w, b, ids.interaction))->released &&
              !static_cast<Interaction *>(ecs_get(w, b, ids.interaction))->clicked,
          "capture outside clip release");
    in = {{5, 10}, -3, false, false, false, 0, nullptr, 0};
    check(ui_tree_interact(t, in) == TREE_OK &&
              near(static_cast<ScrollPosition *>(ecs_get(w, r, ids.scroll))->y, 30),
          "wheel clamp");
    check(ui_tree_layout(t, w, ids, {0, 0, 120, 100}) == TREE_OK && near(computed(w, ids, b).rect.y, 10),
          "layout applies scroll");
    // Raw caller offset can be larger than the current scroll range, e.g.
    // after content shrinks. Wheel movement starts at the displayed offset.
    ScrollPosition stale{0, 1000};
    check(ecs_set(w, r, ids.scroll, &stale) == ECS_OK &&
              ui_tree_layout(t, w, ids, {0, 0, 120, 100}) == TREE_OK &&
              near(computed(w, ids, r).scroll.y, 30),
          "stale scroll clamped in layout");
    in.wheel_y = 1;
    check(ui_tree_interact(t, in) == TREE_OK &&
              near(static_cast<ScrollPosition *>(ecs_get(w, r, ids.scroll))->y, 10),
          "wheel moves immediately from clamped tree offset");
    stale.y = 30;
    check(ecs_set(w, r, ids.scroll, &stale) == ECS_OK &&
              ui_tree_layout(t, w, ids, {0, 0, 120, 100}) == TREE_OK,
          "restore scroll fixture");
    check(ui_begin(ctx, {0, 0, 120, 100}, in) == UI_OK && ui_tree_draw(t, ctx) == TREE_OK &&
              ui_end(ctx) == UI_OK,
          "emit layout frame");
    UiDrawData draw{};
    check(ui_draw_data(ctx, &draw) == UI_OK && draw.vertex_count == 6 && draw.command_count == 1 &&
              draw.commands[0].clip.height == 50,
          "ordinary background node draws and clips");
    // New archetype invalidates cached component pointers.
    check(ecs_despawn(w, b) == ECS_OK && ui_tree_interact(t, in) == TREE_STALE &&
              ui_tree_draw(t, ctx) == TREE_STALE,
          "stale tree rejected");
    ui_destroy(ctx);
    ui_tree_destroy(t);
    ecs_destroy(w);
}
static void keyboard_activation(){
    auto *w=ecs_create({16,64,16});UiComponents ids{};
    check(w&&ui_register_components(w,&ids)==ECS_OK,"keyboard activation registry");
    auto *t=ui_tree_create({16,8,20});check(t,"keyboard activation tree");
    const auto bytes=ui_tree_stats(t).allocated_bytes;
    auto absolute=[](float x){Node n{};n.position_type=PositionType::Absolute;n.left=px(x);n.top=px(0);n.width=px(20);n.height=px(20);return n;};
    const auto raw=spawn(w,ids,absolute(0),{{},0}),first=spawn(w,ids,absolute(20),{{},1}),disabled=spawn(w,ids,absolute(40),{{},2}),second=spawn(w,ids,absolute(60),{{},3});
    const FocusTarget keys{true,true},custom{};const Interaction interaction{};const Disabled off{};
    const EcsEntity controls[]{raw,first,disabled,second};
    for(auto e:controls)check(ecs_add(w,e,ids.interaction,&interaction)==ECS_OK&&ecs_add(w,e,ids.focus,e==raw?&custom:&keys)==ECS_OK,"focusable activation fixture");
    check(ecs_add(w,disabled,ids.disabled,&off)==ECS_OK,"disabled activation control");
    auto layout=[&](){return ui_tree_layout(t,w,ids,{0,0,100,100});};
    auto state=[&](EcsEntity e){return *static_cast<const Interaction *>(ecs_get_const(w,e,ids.interaction));};
    UiTreeRoute route{};auto input=[&](UiInput in){return ui_tree_interact(t,in,&route);};
    auto key=[&](uint32_t keys){UiInput in{};in.mouse={90,90};in.keys_pressed=keys;return input(in);};
    check(layout()==TREE_OK&&key(UI_TAB)==TREE_OK&&route.focused==raw,"raw target focus");
    check(key(UI_ENTER)==TREE_OK&&route.keyboard_target==raw&&route.keyboard_consumed&&!state(raw).clicked,"raw Enter compatibility");
    check(key(UI_TAB|UI_ENTER)==TREE_OK&&route.focused==first&&!state(first).clicked&&!route.keyboard_target.generation,"Tab cannot also activate");
    check(key(UI_ENTER|UI_SPACE)==TREE_OK&&route.keyboard_consumed&&!route.keyboard_target.generation&&state(first).clicked&&
          !state(first).pressed&&!state(first).released&&!state(first).held&&!route.pointer_consumed,"one semantic keyboard click, no synthetic pointer");
    check(key(0)==TREE_OK&&!state(first).clicked,"one event only");
    check(key(UI_TAB)==TREE_OK&&route.focused==second&&!state(disabled).clicked,"Tab skips disabled control");
    check(key(UI_SPACE)==TREE_OK&&state(second).clicked&&!state(first).clicked,"Space activates focused control only");
    check(key(UI_TAB|UI_SHIFT)==TREE_OK&&route.focused==first,"reverse focus");
    check(input({{65,10},0,true,true,false,UI_ENTER,nullptr,0})==TREE_OK&&route.focused==second&&state(second).pressed&&!state(second).clicked,"pointer owns mixed keyboard event");
    check(input({{90,90},0,false,false,true,UI_SPACE,nullptr,0})==TREE_OK&&!state(second).clicked,"release outside cannot activate even with Space");
    check(input({{25,10},0,true,true,false,0,nullptr,0})==TREE_OK&&input({{25,10},0,false,false,true,UI_ENTER,nullptr,0})==TREE_OK&&state(first).clicked,"one real pointer activation with simultaneous key");
    check(ui_tree_stats(t).allocated_bytes==bytes,"no retained tree memory change");
    const auto orphan=spawn(w,ids,absolute(80));check(ecs_add(w,orphan,ids.focus,&keys)==ECS_OK&&layout()==TREE_INVALID,"activation without interaction rejected");
    check(ecs_add(w,orphan,ids.interaction,&interaction)==ECS_OK&&layout()==TREE_OK,"repair orphan activation policy");
    Slider slider{};check(ecs_add(w,orphan,ids.slider,&slider)==ECS_OK&&layout()==TREE_INVALID,"typed slider cannot have a second reducer");
    ui_tree_destroy(t);ecs_destroy(w);puts("ECS UI keyboard activation: raw routing, focus, typed conflict, one event and pointer priority PASS");
}
static void popup_interaction(){
    auto *w=ecs_create({32,64,16});UiComponents ids{};
    check(w&&ui_register_components(w,&ids)==ECS_OK,"popup registry");
    auto *t=ui_tree_create({32,8,20});auto *ctx=ui_create({4096,128,8,1,UiStyle{}});
    check(t&&ctx,"popup tree");
    const size_t bytes=ui_tree_stats(t).allocated_bytes;
    auto absolute=[](float x,float y,float width,float height){Node n{};n.position_type=PositionType::Absolute;n.left=px(x);n.top=px(y);n.width=px(width);n.height=px(height);return n;};
    Interaction interaction{};FocusTarget focus{};
    const auto base=spawn(w,ids,absolute(0,0,100,100),{{},100});
    const auto parent=spawn(w,ids,absolute(20,20,60,60),{{},-100});
    const auto first=spawn(w,ids,absolute(5,5,20,20),{parent,0});
    const auto second=spawn(w,ids,absolute(30,5,20,20),{parent,1});
    const auto nested=spawn(w,ids,absolute(10,30,35,25),{parent,2});
    const auto child=spawn(w,ids,absolute(3,3,12,12),{nested,0});
    const auto nonmodal=spawn(w,ids,absolute(70,0,30,30),{{},200});
    const auto nonmodal_child=spawn(w,ids,absolute(2,2,10,10),{nonmodal,0});
    Popup modal{false,true,true,true},floating{false,false,true,true};
    BackgroundColor red{{1,0,0,1}},green{{0,1,0,1}},blue{{0,0,1,1}};
    check(ecs_add(w,parent,ids.popup,&modal)==ECS_OK&&ecs_add(w,nested,ids.popup,&modal)==ECS_OK&&
          ecs_add(w,nonmodal,ids.popup,&floating)==ECS_OK&&ecs_add(w,base,ids.background,&red)==ECS_OK&&
          ecs_add(w,parent,ids.background,&green)==ECS_OK&&ecs_add(w,nested,ids.background,&blue)==ECS_OK,"actual popup ECS components");
    const EcsEntity controls[]{base,first,second,child,nonmodal_child};
    for(auto e:controls)check(ecs_add(w,e,ids.interaction,&interaction)==ECS_OK&&ecs_add(w,e,ids.focus,&focus)==ECS_OK,"focusable controls");
    const FocusTarget keyboard_button{true,true};check(ecs_set(w,second,ids.focus,&keyboard_button)==ECS_OK,"modal keyboard activation policy");
    auto layout=[&](){return ui_tree_layout(t,w,ids,{0,0,100,100});};
    auto state=[&](EcsEntity e){return *static_cast<const Interaction *>(ecs_get_const(w,e,ids.interaction));};
    auto open=[&](EcsEntity e){return static_cast<const Popup *>(ecs_get_const(w,e,ids.popup))->open;};
    UiTreeRoute route{};auto input=[&](UiInput in){return ui_tree_interact(t,in,&route);};
    check(layout()==TREE_OK&&ui_tree_focus(t,base)==TREE_OK&&ui_tree_focused(t)==base,"initial focus");
    check(input({{5,5},0,true,true,false,0,nullptr,0})==TREE_OK&&state(base).pressed,"underlying capture");
    check(ui_tree_popup_open(t,parent)==TREE_OK&&ui_tree_interact(t,{},&route)==TREE_STALE&&route.pointer_consumed&&layout()==TREE_OK&&ui_tree_focused(t)==first,"modal opening invalidates layout, traps focus and capture");
    check(input({{5,5},0,true,true,false,0,nullptr,0})==TREE_OK&&route.pointer_consumed&&open(parent)&&!route.closed_popup.generation,"captured opening press cannot dismiss new modal");
    check(input({{5,5},0,false,false,true,0,nullptr,0})==TREE_OK&&route.pointer_consumed&&!state(base).clicked&&!state(first).clicked,"release from before open cannot click underlying or popup");
    check(input({{30,30},0,true,true,false,0,nullptr,0})==TREE_OK&&state(first).pressed&&!state(base).pressed&&route.focused==first,"frontmost modal pointer");
    check(input({{30,30},0,false,false,true,0,nullptr,0})==TREE_OK&&state(first).clicked&&!state(base).clicked,"modal click");
    check(input({{5,5},0,false,false,false,UI_TAB,nullptr,0})==TREE_OK&&route.focused==second&&!route.keyboard_target.generation&&route.keyboard_consumed,"Tab stays modal");
    check(input({{5,5},0,false,false,false,UI_SPACE,nullptr,0})==TREE_OK&&state(second).clicked&&!state(base).clicked&&!route.keyboard_target.generation,"modal keyboard activation does not reach background");
    check(input({{5,5},0,false,false,false,UI_TAB|UI_SHIFT,nullptr,0})==TREE_OK&&route.focused==first,"reverse Tab");
    check(input({{5,5},0,false,false,false,UI_ENTER,"z",1})==TREE_OK&&route.keyboard_target==first&&route.keyboard_consumed,"single keyboard and text recipient");
    check(ui_tree_focus(t,second)==TREE_OK&&ui_tree_focus(t,base)==TREE_INVALID&&ui_tree_popup_open(t,nested)==TREE_OK&&layout()==TREE_OK&&route.closed_popup.generation==0&&ui_tree_focused(t)==child,"nested modal restores own focus");
    check(ui_begin(ctx,{0,0,100,100},{})==UI_OK&&ui_tree_draw(t,ctx)==TREE_OK&&ui_end(ctx)==UI_OK,"popup paint");
    UiDrawData draw{};check(ui_draw_data(ctx,&draw)==UI_OK&&draw.vertex_count==18&&draw.vertices[0].color[0]==1&&draw.vertices[6].color[1]==1&&draw.vertices[12].color[2]==1,"popup layers paint above ordinary later order and nested modal paints last");
    check(input({{5,5},0,false,false,false,UI_ESCAPE,nullptr,0})==TREE_OK&&route.closed_popup==nested&&!open(nested)&&open(parent)&&route.keyboard_consumed&&ui_tree_focused(t)==second,"Escape closes only top modal and restores prior focus");
    check(input({{5,5},-1,true,true,false,0,nullptr,0})==TREE_OK&&route.closed_popup==parent&&!open(parent)&&route.pointer_consumed&&route.wheel_consumed&&!state(base).pressed&&ui_tree_focused(t)==base,"outside modal dismissal consumes down and restores base focus");
    check(input({{5,5},0,false,false,true,0,nullptr,0})==TREE_OK&&route.pointer_consumed&&!state(base).clicked,"outside dismissal consumes release too");
    check(input({{5,5},0,true,true,false,0,nullptr,0})==TREE_OK&&state(base).pressed,"next independent gesture admitted");
    check(input({{5,5},0,false,false,true,0,nullptr,0})==TREE_OK&&state(base).clicked,"underlying click works after dismissal");
    check(ui_tree_popup_open(t,nonmodal)==TREE_OK&&layout()==TREE_OK,"nonmodal open");
    check(input({{95,25},-1,true,true,false,0,nullptr,0})==TREE_OK&&route.pointer_consumed&&route.wheel_consumed&&!state(base).pressed&&!state(nonmodal_child).pressed,"blank popup blocks underlying pointer and wheel");
    check(input({{5,5},0,false,false,true,0,nullptr,0})==TREE_OK&&route.pointer_consumed&&!state(base).clicked,"drag from blank popup consumes release outside");
    check(input({{75,5},0,true,true,false,0,nullptr,0})==TREE_OK&&state(nonmodal_child).pressed&&route.focused==nonmodal_child,"nonmodal actual child and focus");
    check(input({{75,5},0,false,false,true,0,nullptr,0})==TREE_OK&&state(nonmodal_child).clicked,"nonmodal click");
    check(ui_tree_popup_close(t,nonmodal)==TREE_OK&&!open(nonmodal)&&ui_tree_focused(t)==base,"programmatic close restores focus");
    check(ui_tree_popup_open(t,nonmodal)==TREE_OK&&layout()==TREE_OK&&input({{5,5},0,true,true,false,0,nullptr,0})==TREE_OK&&route.closed_popup==nonmodal&&route.pointer_consumed&&!state(base).pressed&&
          input({{5,5},0,false,false,true,0,nullptr,0})==TREE_OK&&route.pointer_consumed&&!state(base).clicked,"nonmodal outside dismissal consumes whole gesture");
    check(ui_tree_popup_open(t,parent)==TREE_OK&&layout()==TREE_OK&&ui_tree_focus(t,second)==TREE_OK&&ecs_despawn(w,second)==ECS_OK&&
          input({})==TREE_STALE&&route.keyboard_consumed&&!ui_tree_focused(t).generation,"stale focused generation rejects event");
    const auto replacement=spawn(w,ids,absolute(30,5,20,20),{parent,1});
    check(replacement!=second&&ecs_add(w,replacement,ids.interaction,&interaction)==ECS_OK&&ecs_add(w,replacement,ids.focus,&focus)==ECS_OK&&layout()==TREE_OK&&ui_tree_focused(t)==first&&ui_tree_focus(t,second)==TREE_INVALID,"recycled slot cannot inherit stale focus");
    check(ui_tree_popup_open(t,nested)==TREE_OK&&layout()==TREE_OK&&ui_tree_popup_close(t,parent)==TREE_OK&&!open(parent)&&!open(nested)&&ui_tree_focused(t)==base,"closing parent closes all descendants");
    check(ui_tree_stats(t).allocated_bytes==bytes,"popup routing allocates no new scratch");
    ui_destroy(ctx);ui_tree_destroy(t);ecs_destroy(w);
}
static void retained_slider(){
    auto *w=ecs_create({32,ui_component_count(),16});UiComponents ids{};
    check(w&&ui_register_components(w,&ids)==ECS_OK,"slider registry");
    auto *tree=ui_tree_create({32,8,0});auto *ctx=ui_create({4096,128,8,1,UiStyle{}});
    check(tree&&ctx,"slider tree/context");
    const size_t bytes=ui_tree_stats(tree).allocated_bytes;
    auto absolute=[](float x,float y,float width,float height){Node n{};n.position_type=PositionType::Absolute;
        n.left=px(x);n.top=px(y);n.width=px(width);n.height=px(height);return n;};
    const auto base=spawn(w,ids,absolute(0,0,120,40));
    auto slider=spawn(w,ids,absolute(10,10,100,20),{{},1});
    const FocusTarget focus{};const Interaction interaction{};
    Slider initial{0,10,0,3,0,false};
    const UiColor track{.2f,.2f,.2f,1},fill{.8f,.3f,.1f,1},thumb{.9f,.9f,.9f,1};
    SliderStyle skin{track,fill,thumb,{.3f,.3f,.3f,1},{.4f,.4f,.4f,1},
                     track,track,track,track,fill,4,10,0};
    check(ecs_add(w,base,ids.interaction,&interaction)==ECS_OK&&ecs_add(w,base,ids.focus,&focus)==ECS_OK&&
          ecs_add(w,slider,ids.slider,&initial)==ECS_OK&&ecs_add(w,slider,ids.slider_style,&skin)==ECS_OK&&
          ecs_has(w,slider,ids.interaction)&&static_cast<const FocusTarget *>(ecs_get_const(w,slider,ids.focus))->enabled,
          "slider requires interaction and focus via bundle");
    auto layout=[&](){return ui_tree_layout(tree,w,ids,{0,0,120,40});};
    auto value=[&](){return *static_cast<const Slider *>(ecs_get_const(w,slider,ids.slider));};
    auto state=[&](EcsEntity e){return *static_cast<const Interaction *>(ecs_get_const(w,e,ids.interaction));};
    UiTreeRoute route{};auto input=[&](UiPoint p={},bool down=false,bool press=false,bool release=false,uint32_t keys=0){
        return ui_tree_interact(tree,{p,0,down,press,release,keys,nullptr,0},&route);};
    check(layout()==TREE_OK&&input({60,20},true,true,false,UI_HOME)==TREE_OK&&value().changed&&near(value().value,6)&&
          state(slider).pressed&&!state(base).pressed&&route.focused==slider&&route.pointer_consumed&&!route.keyboard_target.generation,
          "actual pointer, step and focus; pointer beats simultaneous keyboard");
    check(input({65,20},true)==TREE_OK&&near(value().value,6)&&!value().changed&&state(slider).held,"same quantized value emits no change");
    check(input({200,20},false,false,true)==TREE_OK&&near(value().value,10)&&value().changed&&state(slider).released&&
          route.pointer_consumed&&!state(base).clicked,"captured release outside clamps to endpoint");
    check(input({},false,false,false,UI_LEFT)==TREE_OK&&near(value().value,9)&&value().changed&&route.keyboard_consumed&&
          !route.keyboard_target.generation,"partial final step moves to last interior lattice point");
    check(input({},false,false,false,UI_LEFT)==TREE_OK&&near(value().value,6)&&value().changed,"keyboard left step");
    check(input()==TREE_OK&&!value().changed,"change event clears next input");
    check(ui_begin(ctx,{0,0,120,40},{})==UI_OK&&ui_tree_draw(tree,ctx)==TREE_OK&&ui_end(ctx)==UI_OK,"actual slider geometry draw");
    UiDrawData draw{};check(ui_draw_data(ctx,&draw)==UI_OK&&draw.vertex_count==18&&draw.command_count==1&&
        near(draw.vertices[0].position[0],15)&&near(draw.vertices[0].position[1],18)&&near(draw.vertices[1].position[0],105)&&
        near(draw.vertices[7].position[0],69)&&near(draw.vertices[12].position[0],64)&&near(draw.vertices[13].position[0],74)&&
        near(draw.vertices[6].color[0],fill.r)&&near(draw.vertices[12].color[0],thumb.r),"authored skin, thumb and fill are real vertices");
    check(input({},false,false,false,UI_HOME)==TREE_OK&&near(value().value,0)&&input({},false,false,false,UI_END)==TREE_OK&&
        near(value().value,10)&&input({},false,false,false,UI_RIGHT)==TREE_OK&&!value().changed,"Home End and clamp");
    check(input({60,20},true,true)==TREE_OK&&state(slider).held,"capture prior to disable");
    const Disabled disabled{};
    check(ecs_add(w,slider,ids.disabled,&disabled)==ECS_OK&&layout()==TREE_OK&&ui_tree_focus(tree,slider)==TREE_INVALID&&
        input({30,20},false,false,true)==TREE_OK&&route.pointer_consumed&&!state(base).clicked&&!state(slider).released&&!value().changed,
        "disable cancels capture, consumes release, and rejects focus");
    check(input({60,20},true,true)==TREE_OK&&route.pointer_consumed&&!state(base).pressed&&!state(slider).pressed&&
        input({60,20},false,false,true)==TREE_OK&&route.pointer_consumed&&!state(base).clicked,"disabled top widget blocks underlying full gesture");
    check(input({},false,false,false,UI_TAB)==TREE_OK&&route.focused==base,"disabled skipped by Tab");
    check(ecs_remove(w,slider,ids.disabled)==ECS_OK&&layout()==TREE_OK&&ui_tree_focus(tree,slider)==TREE_OK&&
        input({60,20},true,true)==TREE_OK&&state(slider).held,"re-enabled slider captures again");
    const auto old=slider;
    check(ecs_despawn(w,slider)==ECS_OK&&input({},false,false,true)==TREE_STALE&&route.pointer_consumed,"stale tree on destroyed capture");
    slider=spawn(w,ids,absolute(10,10,100,20),{{},1});
    check(slider!=old&&ecs_add(w,slider,ids.slider,&initial)==ECS_OK&&layout()==TREE_OK&&
        input({60,20},false,false,true)==TREE_OK&&route.pointer_consumed&&!state(slider).released&&!state(base).clicked&&!value().changed,
        "recycled entity never inherits capture");
    const Slider continuous{-10,10,0,0,2,false};
    check(ecs_set(w,slider,ids.slider,&continuous)==ECS_OK&&layout()==TREE_OK&&ui_tree_focus(tree,slider)==TREE_OK&&
        input({},false,false,false,UI_RIGHT)==TREE_OK&&near(value().value,2)&&
        input({35,20},true,true)==TREE_OK&&near(value().value,-5),"continuous drag and authored keyboard increment");
    check(input({-100,20},false,false,true)==TREE_OK&&near(value().value,-10),"continuous release clamps min");
    const Slider fixed{4,4,4,0,0};
    check(ecs_set(w,slider,ids.slider,&fixed)==ECS_OK&&layout()==TREE_OK&&ui_tree_focus(tree,slider)==TREE_INVALID&&
        input({60,20},true,true)==TREE_OK&&route.pointer_consumed&&!state(base).pressed&&!value().changed&&
        input({100,20},false,false,true)==TREE_OK&&route.pointer_consumed&&!state(base).clicked&&near(value().value,4),
        "fixed range is implicitly disabled and blocks underlying gesture");
    check(ui_begin(ctx,{0,0,120,40},{})==UI_OK&&ui_tree_draw(tree,ctx)==TREE_OK&&ui_end(ctx)==UI_OK,"fixed slider draw finite");
    const auto before=computed(w,ids,slider).rect;
    const Slider malformed[]{{1,0,0,0,1},{0,1,NAN,0,1},{0,1,2,0,1},{0,1,0,-1,1},{0,1,0,0,0},
                             {0,INFINITY,0,0,1},{0,1,0,0,INFINITY}};
    for(auto invalid:malformed)check(ecs_set(w,slider,ids.slider,&invalid)==ECS_OK&&layout()==TREE_INVALID&&
        rect(computed(w,ids,slider).rect,before.x,before.y,before.width,before.height),"invalid slider fails before layout publish");
    check(ecs_set(w,slider,ids.slider,&initial)==ECS_OK,"restore valid slider");
    skin.thumb_width=NAN;
    check(ecs_add(w,slider,ids.slider_style,&skin)==ECS_OK&&layout()==TREE_INVALID,"invalid skin rejected");
    check(ui_tree_stats(tree).allocated_bytes==bytes,"slider no extra frame memory");
    ui_destroy(ctx);ui_tree_destroy(tree);ecs_destroy(w);
}
static void retained_label_overflow(){
    auto *w=ecs_create({8,ui_component_count(),8});UiComponents ids{};
    auto *tree=ui_tree_create({8,4,0});auto *ctx=ui_create({4096,16,8,1,{}});
    check(w&&tree&&ctx&&ui_register_components(w,&ids)==ECS_OK,"label overflow registry");
    const UiGlyph glyphs[]{{63,4,8,0,8,5,{0,0,.1f,.1f}},{65,4,8,0,8,5,{0,0,.1f,.1f}}};
    const UiFont font{glyphs,2,10,8,1,63,10};const TextFont style{&font,10};
    Node n{};n.width=px(20);n.height=px(20);n.overflow_x=Overflow::Clip;
    const auto label=spawn(w,ids,n);const Text text{"AAAAAAAAAA",10};const TextColor white{{1,1,1,1}};
    check(ecs_add(w,label,ids.text_font,&style)==ECS_OK&&ecs_add(w,label,ids.text,&text)==ECS_OK&&ecs_add(w,label,ids.text_color,&white)==ECS_OK&&
          ui_tree_layout(tree,w,ids,{0,0,100,80})==TREE_OK&&ui_begin(ctx,{0,0,100,80},{})==UI_OK&&
          ui_tree_draw(tree,ctx)==TREE_OK&&ui_end(ctx)==UI_OK,"draw overflowing label");
    UiDrawData draw{};check(ui_draw_data(ctx,&draw)==UI_OK&&draw.vertex_count&&draw.command_count,"label glyphs");
    bool clipped=false;for(uint32_t i=0;i<draw.command_count;++i)if(rect(draw.commands[i].clip,0,0,20,80))clipped=true;
    check(clipped,"own label horizontal clip prevents sibling overlap, vertical remains visible");
    n.width=px(22);n.overflow_x=Overflow::Visible;
    const TextLayout fit{TextAlign::Right,false,true};
    check(ecs_set(w,label,ids.node,&n)==ECS_OK&&ecs_add(w,label,ids.text_layout,&fit)==ECS_OK&&
          ui_tree_layout(tree,w,ids,{0,0,100,80})==TREE_OK&&ui_begin(ctx,{0,0,100,80},{})==UI_OK&&
          ui_tree_draw(tree,ctx)==TREE_OK&&ui_end(ctx)==UI_OK&&ui_draw_data(ctx,&draw)==UI_OK&&
          draw.vertex_count==24&&near(draw.vertices[0].position[0],2),
          "retained ellipsis emits exactly one prefix and three suffix glyphs, right aligned within width");
    clipped=false;for(uint32_t i=0;i<draw.command_count;++i)if(rect(draw.commands[i].clip,0,0,22,80))clipped=true;
    check(clipped,"ellipsis clips its glyph bearings even on otherwise visible overflow");
    ui_destroy(ctx);ui_tree_destroy(tree);ecs_destroy(w);
}
static void retained_clipboard(){
    using namespace clipboard_fixture;
    auto *w=ecs_create({16,ui_component_count(),16});UiComponents ids{};
    auto *tree=ui_tree_create({16,4,0});
    check(w&&tree&&ui_register_components(w,&ids)==ECS_OK,"retained clipboard world");
    const UiGlyph glyphs[]{{63,4,8,0,8,5,{0,0,.1f,.1f}}};
    const UiFont font{glyphs,1,10,8,1,63,10};const TextFont tf{&font,10};
    Node n{};n.position_type=PositionType::Absolute;n.width=px(40);n.height=px(30);
    auto a=spawn(w,ids,n);n.left=px(50);auto b=spawn(w,ids,n);
    char first[16]="first",second[16]="second";
    const TextField sa{first,sizeof(first)},sb{second,sizeof(second)};
    check(ecs_add(w,a,ids.text_font,&tf)==ECS_OK&&ecs_add(w,a,ids.text_field,&sa)==ECS_OK&&
          ecs_add(w,b,ids.text_font,&tf)==ECS_OK&&ecs_add(w,b,ids.text_field,&sb)==ECS_OK,"two retained fields");
    State state{};state.source="\xD0\x90";state.source_bytes=2;const auto clip=adapter(state);
    UiTreeRoute route{};
    auto run=[&](uint32_t keys){UiInput in{};in.keys_pressed=keys;in.clipboard=&clip;return ui_tree_interact(tree,in,&route);};
    auto layout=[&]{return ui_tree_layout(tree,w,ids,{0,0,120,100});};
    check(layout()==TREE_OK&&run(UI_PASTE)==TREE_OK&&!state.reads,"no focus no read");
    check(ui_tree_focus(tree,a)==TREE_OK&&run(UI_SELECT_ALL|UI_COPY)==TREE_OK&&route.clipboard==UiClipboardResult::Copied&&
          route.keyboard_consumed&&!route.keyboard_target.generation&&state.writes==1&&state.written_bytes==5&&
          !memcmp(state.written,"first",5),"retained copy routes exactly once");
    check(run(UI_CUT)==TREE_OK&&route.clipboard==UiClipboardResult::Cut&&!strlen(first)&&!strcmp(second,"second"),"retained cut only focus");
    check(run(UI_TAB|UI_PASTE)==TREE_OK&&route.focused==b&&!state.reads&&route.clipboard==UiClipboardResult::None,"Tab consumes clipboard action");
    check(run(UI_SELECT_ALL|UI_PASTE)==TREE_OK&&route.clipboard==UiClipboardResult::Pasted&&
          !strcmp(second,"\xD0\x90")&&state.reads==1&&state.releases==1,"paste only newly focused field");
    Disabled disabled{true};check(ecs_add(w,b,ids.disabled,&disabled)==ECS_OK&&layout()==TREE_OK&&
          run(UI_PASTE)==TREE_OK&&state.reads==1&&route.clipboard==UiClipboardResult::None,"disabled field no read");
    const auto popup=spawn(w,ids,n);Popup modal{};modal.modal=true;modal.open=true;
    check(ecs_add(w,popup,ids.popup,&modal)==ECS_OK&&layout()==TREE_OK&&ui_tree_focus(tree,a)==TREE_INVALID&&
          run(UI_COPY|UI_PASTE)==TREE_OK&&state.reads==1&&state.writes==2,"modal blocks outside clipboard");
    check(ecs_despawn(w,popup)==ECS_OK&&run(UI_PASTE)==TREE_STALE&&state.reads==1,"stale tree no read");
    ui_tree_destroy(tree);ecs_destroy(w);
}
static void retained_word_editing() {
    auto *w=ecs_create({32,ui_component_count(),16});UiComponents ids{};
    auto *tree=ui_tree_create({32,8,0});
    check(w&&tree&&ui_register_components(w,&ids)==ECS_OK,"word field registry");
    const UiGlyph glyphs[]{{63,4,8,0,8,5,{0,0,.1f,.1f}}};
    const UiFont font{glyphs,1,10,8,1,63,10};
    Node n{};n.position_type=PositionType::Absolute;n.width=px(80);n.height=px(30);
    auto e=spawn(w,ids,n);char text[64]{};
    const TextFont tf{&font,10};const TextField field{text,sizeof(text)};
    check(ecs_add(w,e,ids.text_font,&tf)==ECS_OK&&ecs_add(w,e,ids.text_field,&field)==ECS_OK&&
          ui_tree_layout(tree,w,ids,{0,0,100,100})==TREE_OK&&ui_tree_focus(tree,e)==TREE_OK,"word field focus");
    auto run=[&](uint32_t keys){
        UiInput in{};in.keys_pressed=keys;UiTreeRoute route{};
        return ui_tree_interact(tree,in,&route)==TREE_OK&&route.focused==e&&route.keyboard_consumed;
    };
    word_edit_fixture::exercise(text,run,check);
    ui_tree_destroy(tree);ecs_destroy(w);
}
static void retained_text_field(){
    auto *w=ecs_create({32,ui_component_count(),16});UiComponents ids{};
    check(w&&ui_register_components(w,&ids)==ECS_OK,"text field registry");
    auto *tree=ui_tree_create({32,8,0});auto *ctx=ui_create({4096,128,8,1,UiStyle{}});
    check(tree&&ctx,"text field tree/context");
    const size_t reserved=ui_tree_stats(tree).allocated_bytes;
    // Sorted glyphs, fixed advance; a scaled TextFont doubles cursor advance.
    const UiGlyph glyphs[]{{63,4,8,0,8,5,{0,0,.1f,.1f}},{65,4,8,0,8,5,{0,0,.1f,.1f}},
                           {66,4,8,0,8,5,{0,0,.1f,.1f}},{1040,4,8,0,8,5,{0,0,.1f,.1f}}};
    const UiFont font{glyphs,4,10,8,1,63,10};
    const TextFont normal{&font,10},scaled{&font,20};
    const TextColor white{{1,1,1,1}};const TextFieldStyle skin{{.2f,.4f,.7f,1},{1,1,1,1},{.4f,.4f,.4f,1},1};
    auto absolute=[](float x,float y,float width,float height){Node n{};n.position_type=PositionType::Absolute;
        n.left=px(x);n.top=px(y);n.width=px(width);n.height=px(height);n.padding=all(px(2));return n;};
    const auto a=spawn(w,ids,absolute(0,0,120,40));
    auto b=spawn(w,ids,absolute(10,0,20,30),{{},1});
    char first[16]="A",second[8]="AB",replacement[8]="AB",modal_text[8]="A";
    auto attach=[&](EcsEntity e,char *buffer,size_t cap,const TextFont &f){
        const TextField field{buffer,cap};
        return ecs_add(w,e,ids.text_font,&f)==ECS_OK&&ecs_add(w,e,ids.text_field,&field)==ECS_OK&&
            ecs_add(w,e,ids.text_color,&white)==ECS_OK&&ecs_add(w,e,ids.text_field_style,&skin)==ECS_OK;
    };
    check(attach(a,first,sizeof(first),normal)&&attach(b,second,sizeof(second),scaled)&&ecs_has(w,b,ids.interaction)&&
          static_cast<const FocusTarget *>(ecs_get_const(w,b,ids.focus))->enabled,"field requires interaction/focus/font");
    auto layout=[&](){return ui_tree_layout(tree,w,ids,{0,0,120,80});};
    auto field=[&](EcsEntity e){return *static_cast<const TextField *>(ecs_get_const(w,e,ids.text_field));};
    UiTreeRoute route{};auto input=[&](UiPoint p={},bool down=false,bool press=false,bool release=false,uint32_t keys=0,const char *s=nullptr,size_t bytes=0){
        return ui_tree_interact(tree,{p,0,down,press,release,keys,s,bytes},&route);};
    const char paste[]="\xD0\x90\xD0\x90\n\xff\xF0\x9F\x98\x80";
    check(layout()==TREE_OK&&input({18,8},true,true,false,UI_SELECT_ALL,paste,sizeof(paste)-1)==TREE_OK&&
        route.focused==b&&route.pointer_consumed&&route.keyboard_consumed&&!route.keyboard_target.generation&&
        field(b).changed&&!field(a).changed&&!strcmp(first,"A")&&!strcmp(second,"\xD0\x90\xD0\x90"),
        "overlap single input grant, UTF-8 bounded paste filters invalid scalars");
    check(input({18,8},false,false,true)==TREE_OK&&!field(b).changed&&input({},false,false,false,UI_END)==TREE_OK&&
        input({},false,false,false,UI_LEFT|UI_BACKSPACE)==TREE_OK&&field(b).changed&&!strcmp(second,"\xD0\x90"),
        "UTF-8 scalar navigation/delete not byte deletion");
    check(input({},false,false,false,UI_TAB,"B",1)==TREE_OK&&route.focused==a&&!field(a).changed&&!field(b).changed,
        "Tab consumed and does not insert text");
    check(input({},false,false,false,UI_END,"B",1)==TREE_OK&&field(a).changed&&!strcmp(first,"AB")&&
        input({},false,false,false,UI_ENTER)==TREE_OK&&field(a).submitted&&!field(a).changed,"independent typed events and submit");
    check(input({},false,false,false,UI_SHIFT|UI_TAB)==TREE_OK&&route.focused==b&&!field(a).submitted,"reverse Tab cycles fields");
    memcpy(second,"AB",3);
    TextField reset{second,sizeof(second)};
    check(ecs_set(w,b,ids.text_field,&reset)==ECS_OK&&layout()==TREE_OK&&input({18,8},true,true)==TREE_OK&&
        field(b).edit.cursor==1&&field(b).edit.anchor==1,"scaled glyph midpoint maps to original byte boundary");
    check(input({18,8},false,false,true)==TREE_OK&&input({},false,false,false,UI_END,"ABABA",5)==TREE_OK&&
        field(b).edit.cursor==7&&field(b).edit.scroll>0,"long text reveals scaled caret inside content");
    check(ui_begin(ctx,{0,0,120,80},{})==UI_OK&&ui_tree_draw(tree,ctx)==TREE_OK&&ui_end(ctx)==UI_OK,"draw both real fields");
    UiDrawData draw{};check(ui_draw_data(ctx,&draw)==UI_OK&&draw.vertex_count>0&&draw.command_count>=2,"field glyph and caret vertices");
    bool clipped=false;for(uint32_t i=0;i<draw.command_count;++i)if(rect(draw.commands[i].clip,12,2,16,26))clipped=true;
    check(clipped,"text and caret scissored to content");
    const Disabled disabled{};
    check(ecs_add(w,b,ids.disabled,&disabled)==ECS_OK&&layout()==TREE_OK&&ui_tree_focus(tree,b)==TREE_INVALID&&
        input({18,8},true,true,false,0,"B",1)==TREE_OK&&route.pointer_consumed&&
        input({18,8},false,false,true)==TREE_OK&&!field(a).changed&&!field(b).changed&&!strcmp(first,"AB"),
        "disabled field blocks pointer, rejects focus and text");
    check(ecs_remove(w,b,ids.disabled)==ECS_OK&&layout()==TREE_OK&&ui_tree_focus(tree,a)==TREE_OK,"restore field");
    const auto popup=spawn(w,ids,absolute(40,40,60,30),{{},2});const auto child=spawn(w,ids,absolute(0,0,40,22),{popup,0});
    const Popup modal{false,true,true,true};
    check(ecs_add(w,popup,ids.popup,&modal)==ECS_OK&&attach(child,modal_text,sizeof(modal_text),normal)&&
          layout()==TREE_OK&&ui_tree_popup_open(tree,popup)==TREE_OK&&layout()==TREE_OK,
          "modal field layout");
    check(ui_tree_focused(tree)==child&&input({},false,false,false,UI_END,"B",1)==TREE_OK&&!strcmp(modal_text,"AB")&&
        !strcmp(first,"AB")&&input({},false,false,false,UI_ESCAPE,"B",1)==TREE_OK&&route.closed_popup==popup&&
        ui_tree_focused(tree)==a&&!strcmp(first,"AB"),"modal sole focus and Escape input cannot leak");
    check(input({18,8},true,true)==TREE_OK&&route.focused==b,"capture before recycle");
    auto old=b;
    check(ecs_despawn(w,b)==ECS_OK&&input({18,8},false,false,true)==TREE_STALE&&route.pointer_consumed,"stale field capture");
    b=spawn(w,ids,absolute(10,0,20,30),{{},1});
    check(b!=old&&attach(b,replacement,sizeof(replacement),normal)&&layout()==TREE_OK&&
          input({18,8},false,false,true)==TREE_OK&&route.pointer_consumed&&!field(b).changed&&!strcmp(replacement,"AB"),
          "recycled field cannot inherit capture");
    const auto before=computed(w,ids,b).rect;
    char malformed[3]{char(0xff),'A',0},not_null[2]{'A','B'};
    const TextField invalid[]{{nullptr,2},{malformed,sizeof(malformed)},{not_null,sizeof(not_null)}};
    for(auto invalid_field:invalid)check(ecs_set(w,b,ids.text_field,&invalid_field)==ECS_OK&&layout()==TREE_INVALID&&
         rect(computed(w,ids,b).rect,before.x,before.y,before.width,before.height),"malformed field fails before layout publication");
    check(ui_tree_stats(tree).allocated_bytes==reserved,"retained edit scratch bounded");
    ui_destroy(ctx);ui_tree_destroy(tree);ecs_destroy(w);
}
static uint64_t ns() {
    timespec t{};
    check(clock_gettime(CLOCK_MONOTONIC, &t) == 0, "clock");
    return uint64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
}
static int compare(const void *a, const void *b) {
    auto x = *static_cast<const uint64_t *>(a), y = *static_cast<const uint64_t *>(b);
    return (x > y) - (x < y);
}
static void bench() {
    constexpr uint32_t count = 10000, loops = 101;
    auto *w = ecs_create({count + 1, 64, 8});
    UiComponents ids{};
    check(w && ui_register_components(w, &ids) == ECS_OK, "bench registry");
    auto *t = ui_tree_create({count + 1, 8, 20});
    auto *ctx = ui_create({count * 6, 64, 4, 1, UiStyle{}});
    check(t && ctx, "bench setup");
    Node root{};
    root.width = px(100);
    root.height = px(count);
    root.flex_direction = FlexDirection::Column;
    auto r = spawn(w, ids, root);
    Node n{};
    n.height = px(1);
    n.flex_shrink = 0;
    BackgroundColor bg{{1, 1, 1, 1}};
    for (uint32_t i = 0; i < count; ++i) {
        auto e = spawn(w, ids, n, {r, int32_t(i)});
        check(ecs_add(w, e, ids.background, &bg) == ECS_OK, "bench node");
    }
    uint64_t layout_time[loops], draw_time[loops];
    size_t tree_bytes = ui_tree_stats(t).allocated_bytes, ecs_bytes = ecs_stats(w).allocated_bytes;
    for (uint32_t run = 0; run < loops + 5; ++run) {
        auto start = ns();
        check(ui_tree_layout(t, w, ids, {0, 0, 100, float(count)}) == TREE_OK, "bench layout");
        auto layout_ns = ns() - start;
        start = ns();
        check(ui_begin(ctx, {0, 0, 100, float(count)}, {}) == UI_OK && ui_tree_draw(t, ctx) == TREE_OK &&
                  ui_end(ctx) == UI_OK,
              "bench draw");
        UiDrawData d{};
        check(ui_draw_data(ctx, &d) == UI_OK && d.vertex_count == count * 6 && d.command_count == 1,
              "bench batched geometry");
        if (run >= 5) {
            layout_time[run - 5] = layout_ns;
            draw_time[run - 5] = ns() - start;
        }
    }
    qsort(layout_time, loops, sizeof(uint64_t), compare);
    qsort(draw_time, loops, sizeof(uint64_t), compare);
    check(tree_bytes == ui_tree_stats(t).allocated_bytes && ecs_bytes == ecs_stats(w).allocated_bytes,
          "no tree/ecs allocations in frame");
    printf("UI ECS %u nodes: layout %.3f/%.3f ms, draw %.3f/%.3f ms p50/p95, scratch %zu B, ECS %zu B\n",
           count, layout_time[50] / 1e6, layout_time[95] / 1e6, draw_time[50] / 1e6, draw_time[95] / 1e6,
           tree_bytes, ecs_bytes);
    ui_destroy(ctx);
    ui_tree_destroy(t);
    ecs_destroy(w);
}
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--benchmark")) {
        bench();
        return 0;
    }
    check(argc == 1, "args");
    auto *small=ecs_create({2,ui_component_count()-1,4});check(small,"small world");
    const auto before=ecs_stats(small);UiComponents unchanged{};unchanged.node=77;
    check(ui_register_components(small,&unchanged)==ECS_LIMIT&&unchanged.node==77&&
          ecs_stats(small).components==before.components&&ecs_stats(small).allocated_bytes==before.allocated_bytes,
          "atomic UI bundle exhausted without consuming IDs");
    ecs_destroy(small);
    registry_capacity();retained_frame();sparse_capability_collection();
    layout_tests();
    grid_and_invalid_mapping();
    interaction();
    popup_interaction();keyboard_activation();
    retained_slider();
    retained_label_overflow();
    retained_text_field();retained_clipboard();retained_word_editing();
    puts("ECS UI tests passed");
}
