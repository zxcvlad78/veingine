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
    registry_capacity();
    layout_tests();
    grid_and_invalid_mapping();
    interaction();
    popup_interaction();
    puts("ECS UI tests passed");
}
