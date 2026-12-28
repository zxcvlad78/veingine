#include "../ui_input.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/ui/tree.hpp"
#include "veingine/ui_gl/renderer.hpp"
#include <GL/glew.h>
#include <fontconfig/fontconfig.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
using namespace veingine::ui;
using namespace veingine::ui_gl;
using namespace veingine::ecs;
using namespace veingine::graphics;
using namespace veingine::platform;
struct Palette {
    UiColor canvas, panel, normal, hover, held, accent, muted, text, border;
};
// Demo content only. The core uses no knowledge of these entities/actions/colors.
static Palette palette(bool light) {
    if (light)
        return {{.92f, .94f, .91f, 1}, {.98f, .99f, .97f, 1}, {.86f, .91f, .86f, 1},
                {.76f, .87f, .80f, 1}, {.64f, .80f, .71f, 1}, {.20f, .52f, .42f, 1},
                {.39f, .48f, .43f, 1}, {.13f, .24f, .20f, 1}, {.68f, .76f, .70f, 1}};
    return {{.055f, .07f, .10f, 1}, {.10f, .13f, .18f, 1}, {.16f, .21f, .29f, 1},
            {.20f, .32f, .43f, 1},  {.24f, .43f, .58f, 1}, {.22f, .64f, .82f, 1},
            {.57f, .66f, .76f, 1},  {.92f, .95f, .98f, 1}, {.23f, .31f, .42f, 1}};
}
constexpr uint32_t demo_row_pool=128,demo_items=100000;
enum ActionKind { INCREMENT, SELECT };
struct Action {
    ActionKind kind;
};
struct Demo {
    EcsWorld *world;
    UiComponents ids;
    EcsComponent action;
    const UiFont *font;
    Palette colors;
    EcsEntity root, controls_panel, inc, toggle, track, name_field, count_label, toggle_label, exposure_label, selected_label,radio_label;
    uint32_t count = 0, selected = 0;
    EcsEntity radio_group{},radio_choices[2]{},combo{},combo_popup{},combo_options[3]{},wrap_label{};
    char count_text[64]{}, toggle_text[64]{}, exposure_text[64]{}, selected_text[64]{},radio_text[64]{};
    char name[64]="Veinbash";
    UiTextHistory *name_history{};
    EcsEntity list{},list_bar{},row_nodes[demo_row_pool]{};
    char rows[demo_row_pool][40]{};
};
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "UI ECS demo: %s\n", label);
        exit(1);
    }
}
static EcsEntity node(Demo &d, EcsEntity parent, int order, Node n) {
    EcsEntity e{};
    check(ui_node_spawn(d.world, d.ids, n, {parent, order}, &e) == ECS_OK, "spawn");
    return e;
}
static void add(Demo &d, EcsEntity e, EcsComponent type, const void *data) {
    check(ecs_add(d.world, e, type, data) == ECS_OK, "add data component");
}
static void paint(Demo &d, EcsEntity e, UiColor color, float radius = 0, bool border = false) {
    BackgroundColor b{color};
    add(d, e, d.ids.background, &b);
    if (radius > 0) {
        BorderRadius r{{radius, radius, radius, radius}};
        add(d, e, d.ids.radius, &r);
    }
    if (border) {
        BorderColor c{d.colors.border};
        add(d, e, d.ids.border, &c);
    }
}
static void text(Demo &d, EcsEntity e, const char *value, UiColor color, float size,
                 TextAlign align = TextAlign::Left,bool fit=false) {
    Text t{value, strlen(value)};
    TextFont f{d.font, size};
    TextColor c{color};
    TextLayout layout{align, true, fit};
    add(d, e, d.ids.text, &t);
    add(d, e, d.ids.text_font, &f);
    add(d, e, d.ids.text_color, &c);
    add(d, e, d.ids.text_layout, &layout);
}
static EcsEntity label(Demo &d, EcsEntity p, int order, const char *value, UiColor color, float size = 18,
                       float height = 30,bool fit=false) {
    Node n{};
    n.height = px(height);
    n.flex_shrink = 0;
    auto e = node(d, p, order, n);
    text(d, e, value, color, size,TextAlign::Left,fit);
    return e;
}
static EcsEntity button(Demo &d, EcsEntity p, int order, const char *value, Action action,
                        float height = 36,bool fit=false) {
    Node n{};
    n.height = px(height);
    n.flex_shrink = 0;
    n.padding = {px(2), px(12), px(2), px(12)};
    n.border = all(px(1));
    auto e = node(d, p, order, n);
    paint(d, e, d.colors.normal, 7, true);
    text(d, e, value, d.colors.text, 17, TextAlign::Left,fit);
    Interaction interaction{};
    add(d, e, d.ids.interaction, &interaction);
    add(d, e, d.action, &action);
    return e;
}
static Node panel_node() {
    Node n{};
    n.flex_direction = FlexDirection::Column;
    n.row_gap = px(10);
    n.padding = all(px(16));
    n.border = all(px(1));
    return n;
}
static GridTrack cols[] = {fr(1), fr(1), fr(1)}, rows[] = {fr(1), fr(1)};
static void construct(Demo &d,bool scrollbar) {
    Node root{};
    root.width = percent(100);
    root.height = percent(100);
    root.flex_direction = FlexDirection::Column;
    root.row_gap = px(12);
    root.padding = all(px(12));
    d.root = node(d, {}, 0, root);
    paint(d, d.root, d.colors.canvas);
    Node header{};
    header.height = px(48);
    header.flex_shrink = 0;
    header.padding = all(px(12));
    header.border = all(px(1));
    auto h = node(d, d.root, 0, header);
    paint(d, h, d.colors.panel, 8, true);
    text(d, h, "VEINGINE  /  ECS UI   •   Typed components + flex/grid", d.colors.text, 19);
    Node body{};
    body.flex_grow = 1;
    body.min_height = px(0);
    body.column_gap = px(12);
    auto main = node(d, d.root, 1, body);
    Node side = panel_node();
    side.width = px(220);
    side.flex_shrink = 0;
    auto left = node(d, main, 0, side);
    paint(d, left, d.colors.panel, 10, true);
    label(d, left, 0, "HIERARCHY", d.colors.accent, 17);
    Node list{};
    list.flex_direction = FlexDirection::Column;
    list.flex_grow = 1;
    list.min_height = px(0);
    list.row_gap = px(4);
    list.overflow_y = Overflow::Scroll;
    EcsEntity list_parent=left;
    if(scrollbar){Node row{};row.flex_grow=1;row.min_height=px(0);row.column_gap=px(6);list_parent=node(d,left,1,row);list.min_width=px(0);}
    auto container = node(d, list_parent, 1, list);
    d.list=container;const VirtualList virtual_list{demo_items,32,4,1};
    add(d,container,d.ids.virtual_list,&virtual_list);
    if(scrollbar){
        Node rail{};rail.width=px(14);rail.flex_shrink=0;
        d.list_bar=node(d,list_parent,2,rail);
        const Scrollbar control{d.list,UI_VERTICAL,18,36};
        const ScrollbarStyle skin{d.colors.canvas,d.colors.accent,d.colors.hover,d.colors.held,d.colors.panel,d.colors.normal,d.colors.border,d.colors.accent,1};
        add(d,d.list_bar,d.ids.scrollbar,&control);add(d,d.list_bar,d.ids.scrollbar_style,&skin);
    }
    const VirtualRow row_binding{};const FocusTarget focus{};
    for(uint32_t i=0;i<demo_row_pool;++i){
        d.row_nodes[i]=button(d,container,int(i),d.rows[i],{SELECT},32);
        add(d,d.row_nodes[i],d.ids.virtual_row,&row_binding);add(d,d.row_nodes[i],d.ids.focus,&focus);
    }
    Node center = panel_node();
    center.flex_grow = 1;
    center.min_width = px(0);center.overflow_y=Overflow::Scroll;
    auto middle = node(d, main, 1, center);d.controls_panel=middle;
    const ScrollPosition scroll{};add(d,middle,d.ids.scroll,&scroll);
    paint(d, middle, d.colors.panel, 10, true);
    label(d, middle, 0, "COMPONENT-DRIVEN CONTROLS", d.colors.accent, 18,30,true);
    label(d, middle, 1, "Node + BackgroundColor + Interaction", d.colors.muted, 16, 24,true);
    d.inc = button(d, middle, 2, "Increment counter", {INCREMENT}, 42,true);
    const FocusTarget keyboard_button{true,true,true},reveal_field{true,false,true};
    add(d,d.inc,d.ids.focus,&keyboard_button);
    static constexpr char hint[]="Increment the counter\nDisabled when editing is off.";
    const Tooltip counter_hint{{hint,sizeof(hint)-1},{d.font,17},350000000,true};
    add(d,d.inc,d.ids.tooltip,&counter_hint);
    const ChoiceStyle choice_skin{d.colors.normal,d.colors.hover,d.colors.held,d.colors.panel,d.colors.accent,d.colors.muted,d.colors.border,d.colors.accent,24,1};
    Node choice_row{};choice_row.height=px(40);choice_row.flex_shrink=0;choice_row.column_gap=px(10);
    auto toggle_row=node(d,middle,3,choice_row);
    Node choice{};choice.width=px(36);choice.flex_shrink=0;
    d.toggle=node(d,toggle_row,0,choice);const Checkbox checked{true};
    add(d,d.toggle,d.ids.checkbox,&checked);add(d,d.toggle,d.ids.choice_style,&choice_skin);
    check(ecs_set(d.world,d.toggle,d.ids.focus,&reveal_field)==ECS_OK,"toggle focus reveal policy");
    Node choice_label{};choice_label.flex_grow=1;
    auto caption=node(d,toggle_row,1,choice_label);
    text(d,caption,"Enable slider",d.colors.text,17,TextAlign::Left,true);

    label(d, middle, 4, "Exposure / drag or arrow keys", d.colors.muted, 16, 24,true);
    Node track{};
    track.height = px(28);
    track.flex_shrink = 0;
    track.padding = all(px(2));
    track.border = all(px(1));
    d.track = node(d, middle, 5, track);
    const Slider value{0,1,.65f,.05f,0,false};
    const SliderStyle skin{d.colors.normal,d.colors.accent,d.colors.text,d.colors.hover,d.colors.held,
        d.colors.panel,d.colors.muted,d.colors.border,d.colors.border,d.colors.accent,10,16,1};
    const Disabled state{false};
    add(d,d.track,d.ids.slider,&value);
    check(ecs_set(d.world,d.track,d.ids.focus,&reveal_field)==ECS_OK,"slider focus reveal policy");
    add(d,d.track,d.ids.slider_style,&skin);
    add(d,d.track,d.ids.disabled,&state);
    label(d,middle,6,"Name / UTF-8 field",d.colors.muted,16,24);
    Node edit{};edit.height=px(32);edit.flex_shrink=0;edit.padding=all(px(5));edit.border=all(px(1));
    d.name_field=node(d,middle,7,edit);paint(d,d.name_field,d.colors.normal,6,true);
    const TextFont name_font{d.font,17};const TextColor name_color{d.colors.text};
    TextField field{d.name,sizeof(d.name)};field.history=d.name_history;
    const TextFieldStyle field_skin{d.colors.accent,d.colors.text,d.colors.muted,1};
    add(d,d.name_field,d.ids.text_font,&name_font);add(d,d.name_field,d.ids.text_color,&name_color);
    add(d,d.name_field,d.ids.text_field,&field);add(d,d.name_field,d.ids.text_field_style,&field_skin);
    check(ecs_set(d.world,d.name_field,d.ids.focus,&reveal_field)==ECS_OK,"text focus reveal policy");
    d.radio_group=node(d,middle,8,choice_row);
    for(uint32_t i=0;i<2;++i){
        d.radio_choices[i]=node(d,d.radio_group,int(i*2),choice);const RadioButton option{};
        add(d,d.radio_choices[i],d.ids.radio_button,&option);add(d,d.radio_choices[i],d.ids.choice_style,&choice_skin);
        check(ecs_set(d.world,d.radio_choices[i],d.ids.focus,&reveal_field)==ECS_OK,"radio focus reveal policy");
        auto caption=node(d,d.radio_group,int(i*2+1),choice_label);
        text(d,caption,i?"Precise":"Balanced",d.colors.text,17,TextAlign::Left,true);
    }
    const RadioGroup group{d.radio_choices[0]};
    add(d,d.radio_group,d.ids.radio_group,&group);
    label(d, middle, 9, "Grid: fractional tracks", d.colors.muted, 16, 24);
    Node grid{};
    grid.display = Display::Grid;
    grid.flex_grow = 1;
    grid.min_height = px(0);
    grid.column_gap = px(10);
    grid.row_gap = px(10);
    auto grid_e = node(d, middle, 10, grid);
    GridTemplate template_{cols, 3, rows, 2};
    add(d, grid_e, d.ids.grid, &template_);
    static const char *names[] = {"1fr", "1fr", "1fr", "Span 2", "Auto cell"};
    for (int i = 0; i < 5; ++i) {
        Node cell{};
        cell.border = all(px(1));
        auto e = node(d, grid_e, i, cell);
        paint(d, e, d.colors.normal, 10, true);
        text(d, e, names[i], d.colors.text, 17, TextAlign::Center,true);
        if (i == 3) {
            GridPlacement placement{0, 1, 2, 1};
            add(d, e, d.ids.placement, &placement);
        }
    }
    Node right = side;
    right.width = px(254);
    auto inspector = node(d, main, 2, right);
    paint(d, inspector, d.colors.panel, 10, true);
    label(d, inspector, 0, "INSPECTOR", d.colors.accent, 18);
    d.count_label = label(d, inspector, 1, d.count_text, d.colors.text);
    d.toggle_label = label(d, inspector, 2, d.toggle_text, d.colors.text);
    d.exposure_label = label(d, inspector, 3, d.exposure_text, d.colors.text);
    d.selected_label = label(d, inspector, 4, d.selected_text, d.colors.text);
    d.radio_label=label(d,inspector,5,d.radio_text,d.colors.text);
    d.wrap_label=label(d, inspector, 6, "All values live in ECS", d.colors.muted, 16, 26);
    label(d,inspector,7,"Quality / ComboBox",d.colors.muted,16,24);
    Node dropdown{};dropdown.height=px(36);dropdown.flex_shrink=0;dropdown.padding=all(px(8));
    d.combo=node(d,inspector,8,dropdown);
    const TextFont combo_font{d.font,17};const TextColor combo_ink{d.colors.text};
    add(d,d.combo,d.ids.text_font,&combo_font);add(d,d.combo,d.ids.text_color,&combo_ink);
    add(d,d.combo,d.ids.choice_style,&choice_skin);
    Node dropdown_list{};dropdown_list.position_type=PositionType::Absolute;dropdown_list.width=percent(100);
    dropdown_list.flex_direction=FlexDirection::Column; // height follows actual option children
    d.combo_popup=node(d,d.combo,0,dropdown_list);Popup modal{false,true,true,true};
    modal.placement=PopupPlacement::Below;modal.align=PopupAlign::Center;modal.gap=4;
    add(d,d.combo_popup,d.ids.popup,&modal);paint(d,d.combo_popup,d.colors.panel);
    const char *qualities[]{"Low","Medium (disabled)","High"};
    for(uint32_t i=0;i<3;++i){
        Node option=dropdown;option.padding=all(px(8));
        d.combo_options[i]=node(d,d.combo_popup,int(i),option);
        const RadioButton radio{};add(d,d.combo_options[i],d.ids.radio_button,&radio);
        add(d,d.combo_options[i],d.ids.choice_style,&choice_skin);text(d,d.combo_options[i],qualities[i],d.colors.text,16);
    }
    const Disabled disabled{};add(d,d.combo_options[1],d.ids.disabled,&disabled);
    const RadioGroup quality{d.combo_options[0]};add(d,d.combo_popup,d.ids.radio_group,&quality);
    const ComboBox combo{d.combo_popup};add(d,d.combo,d.ids.combo_box,&combo);

    Node footer{};
    footer.height = px(30);
    footer.flex_shrink = 0;
    auto foot = node(d, d.root, 2, footer);
    text(d, foot, "Native flex/grid layout  |  Typed styling  |  No CSS parser  |  ECS interaction",
         d.colors.muted, 15);
}
static void set_text(Demo &d, EcsEntity e, const char *str) {
    Text t{str, strlen(str)};
    check(ecs_set(d.world, e, d.ids.text, &t) == ECS_OK, "update text");
}
static float exposure(const Demo &d){
    return static_cast<const Slider *>(ecs_get_const(d.world,d.track,d.ids.slider))->value;
}
static bool enabled(const Demo &d){return static_cast<const Checkbox *>(ecs_get_const(d.world,d.toggle,d.ids.checkbox))->checked;}
static EcsEntity combo_selected(const Demo &d){return static_cast<const RadioGroup *>(ecs_get_const(d.world,d.combo_popup,d.ids.radio_group))->selected;}
static bool combo_open(const Demo &d){return static_cast<const Popup *>(ecs_get_const(d.world,d.combo_popup,d.ids.popup))->open;}
static EcsEntity selected_radio(const Demo &d){return static_cast<const RadioGroup *>(ecs_get_const(d.world,d.radio_group,d.ids.radio_group))->selected;}
static bool bind_virtual_rows(Demo &d){
    for(uint32_t i=0;i<demo_row_pool;++i){
        const auto *r=static_cast<const VirtualRow *>(ecs_get_const(d.world,d.row_nodes[i],d.ids.virtual_row));
        if(!r)return false;
        if(!r->changed)continue;
        if(r->item==UINT32_MAX)d.rows[i][0]=0;
        else snprintf(d.rows[i],sizeof(d.rows[i]),"%06u  Node",r->item+1);
        set_text(d,d.row_nodes[i],d.rows[i]);
    }
    return true;
}
static void update(Demo &d,EcsEntity keyboard={}) {
    EcsQuery q{};
    EcsComponent types[] = {d.ids.interaction, d.action};
    check(ecs_query_begin(d.world, {types, 2}, {}, &q) == ECS_OK, "action query");
    EcsBatch batch{};
    while (ecs_query_next(&q, &batch) == ECS_OK)
        for (uint32_t i = 0; i < batch.count; ++i) {
            EcsEntity e = batch.entities[i];
            auto *a = static_cast<Action *>(ecs_get(d.world, e, d.action));
            auto *state = static_cast<Interaction *>(ecs_get(d.world, e, d.ids.interaction));
            if (!a || !state)
                continue;
            const auto *binding=static_cast<const VirtualRow *>(ecs_get_const(d.world,e,d.ids.virtual_row));
            if(state->clicked||e==keyboard){
                if(a->kind==INCREMENT)++d.count;
                else if(binding&&binding->item!=UINT32_MAX)d.selected=binding->item;
            }
            UiColor color = state->held ? d.colors.held : state->hovered ? d.colors.hover : d.colors.normal;
            if(binding&&binding->item==d.selected)color=d.colors.held;
            BackgroundColor b{color};
            ecs_set(d.world, e, d.ids.background, &b);
        }
    // Application action only chooses whether this reusable control is disabled.
    // Input reduction, value and rendering are owned by the UI component.
    const Disabled state{!enabled(d)};
    check(ecs_set(d.world,d.track,d.ids.disabled,&state)==ECS_OK,"slider disabled state");
    snprintf(d.count_text, sizeof(d.count_text), "Clicks: %u", d.count);
    snprintf(d.toggle_text, sizeof(d.toggle_text), "Slider: %s", enabled(d) ? "enabled" : "disabled");
    snprintf(d.exposure_text, sizeof(d.exposure_text), "Exposure: %.2f", exposure(d));
    snprintf(d.selected_text, sizeof(d.selected_text), "Selected: %02u", d.selected + 1);
    set_text(d, d.count_label, d.count_text);
    set_text(d, d.toggle_label, d.toggle_text);
    set_text(d, d.exposure_label, d.exposure_text);
    set_text(d, d.selected_label, d.selected_text);
    snprintf(d.radio_text,sizeof(d.radio_text),"Mode: %s",selected_radio(d)==d.radio_choices[0]?"Balanced":"Precise");
    set_text(d,d.radio_label,d.radio_text);
}
static const char *font_path(FcConfig **fc, FcPattern **match) {
    *fc = FcInitLoadConfigAndFonts();
    if (!*fc)
        return nullptr;
    auto *p = FcNameParse(reinterpret_cast<const FcChar8 *>("sans-serif"));
    if (!p)
        return nullptr;
    FcConfigSubstitute(*fc, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    // A selected sans-serif font may not cover demo Cyrillic text. Pick the
    // first ranked font actually covering the language sample, not the family
    // alone (fallback glyphs would conceal the successful UTF-8 input).
    auto *required=FcCharSetCreate();
    if(!required){FcPatternDestroy(p);return nullptr;}
    bool charset_ok=true;
    for(FcChar32 cp=32;cp<=126&&charset_ok;++cp)charset_ok=FcCharSetAddChar(required,cp);
    for(FcChar32 cp=0x410;cp<=0x44f&&charset_ok;++cp)charset_ok=FcCharSetAddChar(required,cp);
    charset_ok=charset_ok&&FcCharSetAddChar(required,0x401)&&FcCharSetAddChar(required,0x451)&&
               FcPatternAddCharSet(p,FC_CHARSET,required);
    if(!charset_ok){FcCharSetDestroy(required);FcPatternDestroy(p);return nullptr;}
    FcResult result;auto *fonts=FcFontSort(*fc,p,FcFalse,nullptr,&result);
    if(fonts){for(int i=0;i<fonts->nfont&&!*match;++i){FcCharSet *provided=nullptr;
        if(FcPatternGetCharSet(fonts->fonts[i],FC_CHARSET,0,&provided)==FcResultMatch&&FcCharSetIsSubset(required,provided))
            *match=FcPatternDuplicate(fonts->fonts[i]);
    }FcFontSetDestroy(fonts);}
    FcCharSetDestroy(required);FcPatternDestroy(p);
    FcChar8 *f = nullptr;
    return *match && FcPatternGetString(*match, FC_FILE, 0, &f) == FcResultMatch
               ? reinterpret_cast<const char *>(f)
               : nullptr;
}
static bool capture(int w, int h, const char *path, RenderError *e) {
    if (w <= 0 || h <= 0 || w > INT_MAX / 4 || size_t(w) > SIZE_MAX / 4 / size_t(h))
        return false;
    size_t bytes = size_t(w) * h * 4;
    auto *pixels = static_cast<uint8_t *>(malloc(bytes));
    if (!pixels)
        return false;
    bool ok = read_rgba({0, 0, w, h}, pixels, bytes, e);
    if (ok && path) {
        auto *surface = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, pixels, w * 4);
        ok = surface && SDL_FlipSurface(surface, SDL_FLIP_VERTICAL) && SDL_SaveBMP(surface, path);
        if (surface)
            SDL_DestroySurface(surface);
    }
    if (ok) {
        size_t bright = 0, dark = 0;
        for (size_t i = 0; i < bytes; i += 4) {
            bright += pixels[i] > 170 && pixels[i + 1] > 170 && pixels[i + 2] > 170;
            dark += pixels[i] < 85 && pixels[i + 1] < 100 && pixels[i + 2] < 115;
        }
        ok = bright > 100 && dark > 100;
    }
    free(pixels);
    return ok;
}
static bool keyboard_adapter_smoke(){
    namespace ex=veingine::examples;
    SDL_KeyboardEvent event{};event.scancode=SDL_SCANCODE_LEFT;event.mod=SDL_Keymod(SDL_KMOD_CTRL|SDL_KMOD_SHIFT);
    event.repeat=true;UiInput in{};
    if(!ex::ui_keyboard(in,event)||in.keys_pressed!=(UI_LEFT|UI_WORD|UI_SHIFT))return false;
    in={};event.mod=SDL_Keymod(SDL_KMOD_CTRL|SDL_KMOD_ALT);
    if(!ex::ui_keyboard(in,event)||in.keys_pressed!=UI_LEFT)return false;
    in={};event.repeat=false;event.mod=SDL_KMOD_GUI;
    if(!ex::ui_keyboard(in,event)||in.keys_pressed!=UI_LEFT)return false;
    in={};event.mod=SDL_KMOD_CTRL;
    if(ex::ui_keyboard(in,event,UI_ENTER)||in.keys_pressed)return false;
    event.scancode=SDL_SCANCODE_V;
    if(ex::ui_keyboard(in,event,UINT32_MAX,false)||in.keys_pressed||in.clipboard)return false;
    if(!ex::ui_keyboard(in,event)||in.keys_pressed!=UI_PASTE||!in.clipboard)return false;
    in={};event.scancode=SDL_SCANCODE_Z;event.mod=SDL_KMOD_CTRL;
    if(!ex::ui_keyboard(in,event)||in.keys_pressed!=UI_UNDO||in.clipboard)return false;
    in={};event.mod=SDL_Keymod(SDL_KMOD_GUI|SDL_KMOD_SHIFT);
    if(!ex::ui_keyboard(in,event)||in.keys_pressed!=(UI_REDO|UI_SHIFT)||in.clipboard)return false;
    in={};event.scancode=SDL_SCANCODE_Y;event.mod=SDL_KMOD_CTRL;
    if(ex::ui_keyboard(in,event,UI_ENTER)||in.keys_pressed)return false;
    if(!ex::ui_keyboard(in,event)||in.keys_pressed!=UI_REDO)return false;
    in={};event.repeat=true;
    if(ex::ui_keyboard(in,event)||in.keys_pressed)return false;
    in={};event.scancode=SDL_SCANCODE_KP_ENTER;event.mod=SDL_KMOD_NONE;event.repeat=true;
    if(ex::ui_keyboard(in,event)||in.keys_pressed)return false;
    event.repeat=false;
    return ex::ui_keyboard(in,event)&&in.keys_pressed==UI_ENTER;
}
// Authored narrow-window fixture, using the same retained text and passive
// tooltip paths as the ordinary demo; both are verified from the actual
// generated glyph stream before the captured OpenGL frame is accepted.
static void setup_wrap_smoke(Demo &d){
    static constexpr char paragraph[]="One source of truth keeps UI labels readable without extra widgets.";
    static constexpr char hint[]="Every tooltip uses the same ECS text and font data. It wraps across the available viewport instead of cutting off the end of a long sentence. AV kerning and Cyrillic: \xD0\x90.";
    auto *node=static_cast<Node *>(ecs_get(d.world,d.wrap_label,d.ids.node));
    auto *tooltip=static_cast<Tooltip *>(ecs_get(d.world,d.inc,d.ids.tooltip));
    check(node&&tooltip,"wrap smoke fixture");
    node->height=px(72);
    const Text text{paragraph,sizeof(paragraph)-1};
    const TextLayout wrap{TextAlign::Left,true,false,true};
    check(ecs_set(d.world,d.wrap_label,d.ids.text,&text)==ECS_OK&&
          ecs_set(d.world,d.wrap_label,d.ids.text_layout,&wrap)==ECS_OK,"wrapped retained fixture");
    tooltip->text={hint,sizeof(hint)-1};
    tooltip->max_width=360; // authored fixture width independent of viewport
}
static uint32_t glyph_quads(const UiFont &font,Text text){
    uint32_t count=0;
    for(size_t offset=0;offset<text.length;){
        const auto cp=ui_utf8_next(text.bytes,text.length,&offset);
        if(cp=='\r'||cp=='\n')continue;
        if(const auto *glyph=ui_font_glyph(font,cp);glyph&&glyph->width>0&&glyph->height>0)++count;
    }
    return count;
}
static bool wrapped_glyph_stream(const UiDrawData &data,const UiCommand &cmd,uint32_t expected,float line_height){
    if(!expected||cmd.count%6||cmd.count/6!=expected||cmd.first>data.vertex_count||
       cmd.count>data.vertex_count-cmd.first)return false;
    float low=INFINITY,high=-INFINITY;
    for(uint32_t i=0;i<cmd.count;i+=6){
        const float y=data.vertices[cmd.first+i].position[1];
        low=fminf(low,y);high=fmaxf(high,y);
    }
    return high-low>=line_height; // fixture needs multiple actual lines
}
static bool verify_wrap_smoke(const Demo &d,const UiDrawData &data){
    const auto *label=static_cast<const ComputedNode *>(ecs_get_const(d.world,d.wrap_label,d.ids.computed));
    const auto *text=static_cast<const Text *>(ecs_get_const(d.world,d.wrap_label,d.ids.text));
    const auto *face=static_cast<const TextFont *>(ecs_get_const(d.world,d.wrap_label,d.ids.text_font));
    const auto *tip=static_cast<const Tooltip *>(ecs_get_const(d.world,d.inc,d.ids.tooltip));
    if(!label||!text||!face||!tip||!data.command_count)return false;
    const auto expected_label=glyph_quads(*d.font,*text),expected_hint=glyph_quads(*d.font,tip->text);
    const float nominal=d.font->nominal_size>0?d.font->nominal_size:d.font->line_height;
    const auto box=label->content;bool label_ok=false;
    for(uint32_t i=0;i<data.command_count;++i){
        const auto cmd=data.commands[i];const auto clip=cmd.clip;
        if(cmd.texture==d.font->texture&&clip.x==box.x&&clip.y==box.y&&clip.width==box.width&&clip.height==box.height&&
           wrapped_glyph_stream(data,cmd,expected_label,d.font->line_height*face->size/nominal))label_ok=true;
    }
    const auto &last=data.commands[data.command_count-1];
    const bool hint_ok=last.texture==d.font->texture&&last.clip.width<=tip->max_width&&wrapped_glyph_stream(data,last,expected_hint,d.font->line_height*tip->font.size/nominal);
    printf("UI demo: wrapped label %u glyphs, tooltip %u glyphs, retained/tooltip multiline %d/%d\n",
           expected_label,expected_hint,int(label_ok),int(hint_ok));
    return label_ok&&hint_ok;
}
int main(int argc, char **argv) {
    bool smoke = false, light = false, focus_scroll_smoke=false, kerning=false;
    bool popup_smoke=false,popup_near_bottom=false,wrap_smoke=false,preedit_smoke=false,scrollbar_smoke=false;
    const char *capture_path = nullptr, *path = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--smoke"))
            smoke = true;
        else if (!strcmp(argv[i], "--focus-scroll-smoke"))
            focus_scroll_smoke=smoke=true;
        else if (!strcmp(argv[i], "--popup-placement-smoke"))
            popup_near_bottom=popup_smoke=smoke=true;
        else if (!strcmp(argv[i], "--popup-below-smoke"))
            popup_smoke=smoke=true;
        else if (!strcmp(argv[i], "--wrapped-text-smoke"))
            wrap_smoke=smoke=true;
        else if(!strcmp(argv[i],"--preedit-smoke"))preedit_smoke=smoke=true;
        else if(!strcmp(argv[i],"--scrollbar-smoke"))scrollbar_smoke=smoke=true;
        else if (!strcmp(argv[i], "--kerning"))
            kerning = true;
        else if (!strcmp(argv[i], "--light"))
            light = true;
        else if (!strcmp(argv[i], "--capture") && i + 1 < argc)
            capture_path = argv[++i];
        else if (!strcmp(argv[i], "--font") && i + 1 < argc)
            path = argv[++i];
        else
            return 2;
    }
    FcConfig *fc = nullptr;
    FcPattern *match = nullptr;
    if (!path)
        path = font_path(&fc, &match);
    UiFontAtlas atlas{};
    UiCodepointRange ranges[] = {{32, 126}, {0x400, 0x4ff}, {0x2022, 0x2022}};
    UiFontConfig font_config{path,20,1024,512,512,ranges,3,'?'};
    if(kerning){
        font_config.max_kerning_queries=uint64_t(font_config.max_glyphs)*font_config.max_glyphs;
        font_config.max_kerning_pairs=uint32_t(font_config.max_kerning_queries);
    }
    check(path&&ui_font_build(&atlas,font_config)==UI_OK,"build font");
    if(smoke&&kerning)printf("Native kerning pairs: %u\n",atlas.font.kerning_count);
    if(smoke){const auto *glyph=ui_font_glyph(atlas.font,0x410);check(glyph&&glyph->codepoint==0x410,"demo Cyrillic glyph present");}
    if (match)
        FcPatternDestroy(match);
    if (fc)
        FcConfigDestroy(fc);
    Window window{};
    WindowError we{};
    RenderError error{};
    Texture font_texture{};
    UiGlRenderer render{};
    if(!smoke||preedit_smoke)check(SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI,"composition"),"SDL composition UI hint");
    const bool narrow=popup_near_bottom||wrap_smoke||((preedit_smoke||scrollbar_smoke)&&light);
    check(window_open(&window, {"Veingine ECS UI", narrow?720:1120, narrow?560:700, 3, 3, 0, smoke, true}, &we), we.message);
    SDL_SetWindowMinimumSize(window.handle, 720, 560);
    if(smoke)check(keyboard_adapter_smoke(),"shared SDL keyboard event policy");
    check(texture_create(&font_texture, int(atlas.width), int(atlas.height), TextureFormat::mask8,
                         TextureFilter::linear, atlas.pixels, &error) &&
              ui_gl_create(&render, &error),
          error.message);
    atlas.font.texture = font_texture.id;
    ui_font_release_pixels(&atlas);
    const auto colors=palette(light);
    const UiStyle style{colors.panel,colors.normal,colors.hover,colors.held,colors.border,colors.text,colors.accent,8,1,6};
    auto *ctx =
        ui_create({100000, 2048, 16, font_texture.id, style, {.5f / atlas.width, .5f / atlas.height}});
    auto *tree = ui_tree_create({256, 16, 30,sizeof(Demo::name)});
    Demo demo{};
    demo.world = ecs_create({256, ui_component_count()+1, 8});
    demo.font = &atlas.font;
    demo.colors = palette(light);
    check(ctx && tree && demo.world && ui_register_components(demo.world, &demo.ids) == ECS_OK &&
              ecs_register(demo.world, {sizeof(Action), alignof(Action), ECS_SPARSE}, &demo.action) == ECS_OK,
          "data registry");
    demo.name_history=ui_text_history_create(64,sizeof(demo.name)*8);
    check(demo.name_history,"text history reserve");
    construct(demo,!smoke||scrollbar_smoke);
    if(wrap_smoke)setup_wrap_smoke(demo);
    if(popup_near_bottom){
        // Authored test layout: anchor the actual trigger at the panel's foot.
        // The popup uses the same placement policy as the ordinary demo.
        auto *trigger=static_cast<Node *>(ecs_get(demo.world,demo.combo,demo.ids.node));
        check(trigger,"popup fixture trigger");
        trigger->position_type=PositionType::Absolute;trigger->left=px(0);trigger->right=px(0);
        trigger->bottom=px(0);
    }
    if(focus_scroll_smoke){
        // Force overflow in an ordinary panel without changing the normal demo.
        auto *panel=static_cast<Node *>(ecs_get(demo.world,demo.controls_panel,demo.ids.node));
        check(panel,"focus fixture panel");panel->height=px(220);panel->align_self=Align::Start;
    }
    update(demo);
    bool running = true, success = false, pending_cancel = false;
    bool pointer_inside=smoke||(SDL_GetWindowFlags(window.handle)&SDL_WINDOW_MOUSE_FOCUS),
         window_focused=smoke||(SDL_GetWindowFlags(window.handle)&SDL_WINDOW_INPUT_FOCUS);
    veingine::examples::UiEventState input_state{};
    input_state.modifiers = SDL_GetModState();
    unsigned frames = 0;
    while (running) {
        uint64_t start = SDL_GetTicksNS();
        namespace ex = veingine::examples;
        int w = 0, h = 0, pw = 0, ph = 0;
        auto sizes = [&] {
            return window_sizes(window, &w, &h, &pw, &ph) && w > 0 && h > 0 && pw > 0 && ph > 0;
        };
        bool ready = sizes(), ok = true;
        auto layout_demo=[&](UiRect viewport){
            return ui_tree_layout(tree,demo.world,demo.ids,viewport)==TREE_OK&&bind_virtual_rows(demo);
        };
        auto dispatch = [&](UiInput event) {
            event.time_ns=SDL_GetTicksNS();event.pointer_available=window_focused&&pointer_inside;
            if (!ready) {
                pending_cancel = true;
                input_state.down = false;
                return true;
            }
            const UiRect viewport{0, 0, float(w), float(h)};
            UiTreeRoute route{};
            if(!layout_demo(viewport))return false;
            const bool was_composing=ui_tree_preedit_active(tree);
            if(ui_tree_interact(tree,event,&route)!=TREE_OK)return false;
            update(demo,(event.keys_pressed&UI_ENTER)?route.keyboard_target:EcsEntity{});
            if(route.layout_required&&!layout_demo(viewport))return false;
            const bool focused=ui_tree_focused(tree)==demo.name_field;
            UiTextInputArea area{};
            const bool has_area=focused&&ui_tree_text_input_area(tree,&area);
            if(!smoke){
                if(!ex::ui_sync_text_input(window.handle,focused&&window_focused,was_composing,ui_tree_preedit_active(tree),event,has_area?&area:nullptr))return false;
            }else if(preedit_smoke&&has_area&&!ex::ui_apply_text_area(window.handle,area))return false;
            return true;
        };
        auto deliver = [&](const SDL_Event &ev) {
            if(ev.type==SDL_EVENT_WINDOW_FOCUS_LOST)window_focused=false;
            else if(ev.type==SDL_EVENT_WINDOW_FOCUS_GAINED)window_focused=true;
            else if(ev.type==SDL_EVENT_WINDOW_MOUSE_LEAVE)pointer_inside=false;
            else if(ev.type==SDL_EVENT_WINDOW_MOUSE_ENTER||ev.type==SDL_EVENT_MOUSE_MOTION)pointer_inside=true;
            // Cancel a capture left behind by a temporarily unavailable drawable
            // before translating the next event, rather than dropping its new edge.
            if (pending_cancel && ready) {
                pending_cancel = false;
                if (!dispatch(ex::ui_cancel(input_state)))
                    return false;
            }
            UiInput event{};
            const auto kind = ex::ui_event(input_state, ev, &event);
            if (kind == ex::UiEventKind::close) {
                running = false;
                return true;
            }
            if (kind == ex::UiEventKind::resized) {
                ready = sizes();
                if (ready)
                    pending_cancel = false; // event is already a cancellation
            }
            return kind == ex::UiEventKind::ignored || dispatch(event);
        };

        SDL_Event ev{};
        while (ok && running && SDL_PollEvent(&ev))
            ok = deliver(ev);
        if (!running || !ok)
            break;
        ready = sizes();
        if (!ready) {
            pending_cancel = true;
            input_state.down = false;
            SDL_Delay(16);
            continue;
        }
        if (pending_cancel) {
            pending_cancel = false;
            if (!dispatch(ex::ui_cancel(input_state)))
                break;
        }
        const UiRect viewport{0, 0, float(w), float(h)};
        if (!layout_demo(viewport))
            break;
        if(scrollbar_smoke){
            const auto bar=*static_cast<const ComputedNode*>(ecs_get_const(demo.world,demo.list_bar,demo.ids.computed));
            const auto list=*static_cast<const ComputedNode*>(ecs_get_const(demo.world,demo.list,demo.ids.computed));
            const auto offset=[&](){return static_cast<const ScrollPosition*>(ecs_get_const(demo.world,demo.list,demo.ids.scroll))->y;};
            const auto tail_visible=[&](){
                for(auto row:demo.row_nodes){const auto *binding=static_cast<const VirtualRow*>(ecs_get_const(demo.world,row,demo.ids.virtual_row));
                    if(binding&&binding->item==demo_items-1)return true;}
                return false;
            };
            SDL_Event motion{};motion.type=SDL_EVENT_MOUSE_MOTION;motion.motion.x=bar.content.x+bar.content.width*.5f;
            motion.motion.y=bar.content.y+bar.content.height;
            if(frames==0){
                SDL_Event gained{};gained.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
                SDL_Event enter{};enter.type=SDL_EVENT_WINDOW_MOUSE_ENTER;
                const UiPoint grab{motion.motion.x,bar.content.y+8};
                ok=deliver(gained)&&deliver(enter)&&deliver(ex::ui_button_event(grab,true))&&offset()==0&&ui_tree_focused(tree)==demo.list_bar;
                ok=ok&&deliver(motion)&&dispatch(ex::ui_snapshot(input_state))&&offset()==list.max_scroll.y&&tail_visible();
                ok=ok&&deliver(ex::ui_button_event({motion.motion.x,motion.motion.y},false))&&demo.selected==0;
            }else if(frames==1){
                SDL_Event home{};home.type=SDL_EVENT_KEY_DOWN;home.key.scancode=SDL_SCANCODE_HOME;
                SDL_Event down=home;down.key.scancode=SDL_SCANCODE_DOWN;
                ok=deliver(home)&&offset()==0&&deliver(down)&&offset()==36;
            }else if(frames==2){
                SDL_Event end{};end.type=SDL_EVENT_KEY_DOWN;end.key.scancode=SDL_SCANCODE_END;
                ok=deliver(end)&&offset()==list.max_scroll.y&&tail_visible()&&demo.selected==0&&ui_tree_focused(tree)==demo.list_bar;
                if(ok)printf("UI demo: actual SDL scrollbar drag, Home/Down/End, %u virtual items, offset %.2f PASS\n",demo_items,offset());
            }
        }else if(preedit_smoke){
            if(frames==0){
                const auto *node=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.name_field,demo.ids.computed));
                const UiPoint point{node->content.x+node->content.width*.5f,node->content.y+node->content.height*.5f};
                SDL_Event select{};select.type=SDL_EVENT_KEY_DOWN;select.key.key=SDLK_A;select.key.mod=SDL_KMOD_CTRL;
                SDL_Event text{};text.type=SDL_EVENT_TEXT_INPUT;text.text.text="Original";
                SDL_Event edit{};edit.type=SDL_EVENT_TEXT_EDITING;edit.edit.text="Rune \xd0\x96";edit.edit.start=5;edit.edit.length=1;
                ok=deliver(ex::ui_button_event(point,true))&&deliver(ex::ui_button_event(point,false))&&deliver(select)&&deliver(text)&&deliver(select)&&deliver(edit)&&
                    ui_tree_preedit_active(tree)&&!strcmp(demo.name,"Original");
                UiTextInputArea area{};SDL_Rect native{};int cursor{};
                ok=ok&&ui_tree_text_input_area(tree,&area)&&SDL_GetTextInputArea(window.handle,&native,&cursor)&&
                    native.w>0&&native.h>0&&cursor>=0&&cursor<=native.w&&fabsf(float(native.x+cursor)-(area.rect.x+area.cursor))<=1.f;
                if(ok)printf("UI demo: %dx%d IME preedit, logical SDL candidate caret %d,%d PASS\n",w,h,native.x+cursor,native.y);
            }else if(frames==1){
                const auto h=ui_text_history_stats(demo.name_history);
                SDL_Event enter{};enter.type=SDL_EVENT_KEY_DOWN;enter.key.key=SDLK_RETURN;
                ok=deliver(enter)&&ui_tree_preedit_active(tree)&&!strcmp(demo.name,"Original")&&
                    !static_cast<const TextField *>(ecs_get_const(demo.world,demo.name_field,demo.ids.text_field))->submitted&&
                    ui_text_history_stats(demo.name_history).undo==h.undo;
            }else if(frames==2){
                const auto h=ui_text_history_stats(demo.name_history);
                SDL_Event text{};text.type=SDL_EVENT_TEXT_INPUT;text.text.text="Rune \xd0\x96";
                SDL_Event undo{};undo.type=SDL_EVENT_KEY_DOWN;undo.key.scancode=SDL_SCANCODE_Z;undo.key.mod=SDL_KMOD_CTRL;
                SDL_Event redo=undo;redo.key.mod=SDL_Keymod(SDL_KMOD_CTRL|SDL_KMOD_SHIFT);
                ok=deliver(text)&&!ui_tree_preedit_active(tree)&&!strcmp(demo.name,"Rune \xd0\x96")&&
                    ui_text_history_stats(demo.name_history).undo==h.undo+1&&deliver(undo)&&!strcmp(demo.name,"Original")&&
                    deliver(redo)&&!strcmp(demo.name,"Rune \xd0\x96");
                SDL_Event edit{};edit.type=SDL_EVENT_TEXT_EDITING;edit.edit.text="Cancel";edit.edit.start=6;edit.edit.length=0;
                SDL_Event escape{};escape.type=SDL_EVENT_KEY_DOWN;escape.key.key=SDLK_ESCAPE;
                ok=ok&&deliver(edit)&&ui_tree_preedit_active(tree)&&deliver(escape)&&!ui_tree_preedit_active(tree)&&
                    !strcmp(demo.name,"Rune \xd0\x96")&&ui_tree_focused(tree)==demo.name_field;
            }
        }else if(focus_scroll_smoke){
            // Actual SDL key events follow the same adapter, input routing,
            // layout_required/rebind and draw path as the normal UI demo.
            const auto *n=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.inc,demo.ids.computed));
            const UiPoint point{n->rect.x+n->rect.width*.5f,n->rect.y+n->rect.height*.5f};
            ok=deliver(ex::ui_button_event(point,true))&&deliver(ex::ui_button_event(point,false))&&ui_tree_focused(tree)==demo.inc;
            SDL_Event tab{};tab.type=SDL_EVENT_KEY_DOWN;tab.key.key=SDLK_TAB;
            const EcsEntity expected[]{demo.toggle,demo.track,demo.name_field};
            for(auto target:expected)ok=ok&&deliver(tab)&&ui_tree_focused(tree)==target;
            const auto *scroll=static_cast<const ScrollPosition *>(ecs_get_const(demo.world,demo.controls_panel,demo.ids.scroll));
            const auto *field=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.name_field,demo.ids.computed));
            ok=ok&&scroll&&scroll->y>0&&field&&field->rect.y>=field->clip.y&&field->rect.y+field->rect.height<=field->clip.y+field->clip.height;
            if(ok)printf("UI demo: actual SDL Tab reveals text field; scroll=%.2f, focused field visible PASS\n",scroll->y);
        }else if(wrap_smoke){
            const auto *source=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.inc,demo.ids.computed));
            SDL_Event motion{};motion.type=SDL_EVENT_MOUSE_MOTION;
            motion.motion.x=source->rect.x+source->rect.width*.5f;
            motion.motion.y=source->rect.y+source->rect.height*.5f;
            SDL_Event gained{};gained.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
            ok=deliver(gained)&&deliver(motion)&&dispatch(ex::ui_snapshot(input_state))&&!ui_tree_tooltip(tree).generation;
            SDL_Delay(375); // same real hover delay as the normal smoke
        }else if(popup_smoke){
            if(frames==0){
                const auto *anchor=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.combo,demo.ids.computed));
                const UiPoint point{anchor->rect.x+anchor->rect.width*.5f,anchor->rect.y+anchor->rect.height*.5f};
                ok=deliver(ex::ui_button_event(point,true))&&deliver(ex::ui_button_event(point,false))&&combo_open(demo);
                const auto *popup=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.combo_popup,demo.ids.computed));
                const auto *policy=static_cast<const Popup *>(ecs_get_const(demo.world,demo.combo_popup,demo.ids.popup));
                ok=ok&&popup&&policy&&popup->visible&&popup->laid_out&&
                    popup->rect.x>=popup->clip.x&&popup->rect.x+popup->rect.width<=popup->clip.x+popup->clip.width&&
                    popup->rect.y>=popup->clip.y&&popup->rect.y+popup->rect.height<=popup->clip.y+popup->clip.height&&
                    (popup_near_bottom?popup->rect.y+popup->rect.height+policy->gap<=anchor->rect.y:
                        popup->rect.y>=anchor->rect.y+anchor->rect.height+policy->gap);
                if(ok)printf("UI demo: actual %dx%d dropdown %s; anchor %.1f,%.1f,%.1f,%.1f popup %.1f,%.1f,%.1f,%.1f PASS\n",
                    w,h,popup_near_bottom?"above":"below",anchor->rect.x,anchor->rect.y,anchor->rect.width,anchor->rect.height,
                    popup->rect.x,popup->rect.y,popup->rect.width,popup->rect.height);
            }else if(frames==1){
                const auto *option=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.combo_options[2],demo.ids.computed));
                const UiPoint point{option->rect.x+option->rect.width*.5f,option->rect.y+option->rect.height*.5f};
                ok=deliver(ex::ui_button_event(point,true))&&deliver(ex::ui_button_event(point,false))&&!combo_open(demo)&&
                    combo_selected(demo)==demo.combo_options[2]&&ui_tree_focused(tree)==demo.combo;
            }else if(frames==2){
                SDL_Event enter{};enter.type=SDL_EVENT_KEY_DOWN;enter.key.key=SDLK_RETURN;
                ok=deliver(enter)&&combo_open(demo);
                SDL_Event escape{};escape.type=SDL_EVENT_KEY_DOWN;escape.key.key=SDLK_ESCAPE;
                ok=ok&&deliver(escape)&&!combo_open(demo)&&combo_selected(demo)==demo.combo_options[2]&&ui_tree_focused(tree)==demo.combo;
            }
        }else if (smoke && frames<=4) {
            // Toggle off, attempt blocked pointer, toggle on, then drag.
            const EcsEntity e = frames==0?demo.inc:(frames==1||frames==3)?demo.toggle:demo.track;
            const auto *n=static_cast<const ComputedNode *>(ecs_get(demo.world,e,demo.ids.computed));
            UiPoint point{n->rect.x+n->rect.width*.5f,n->rect.y+n->rect.height*.5f};
            if(e==demo.track){const auto *skin=static_cast<const SliderStyle *>(ecs_get_const(demo.world,e,demo.ids.slider_style));
                const float thumb=fminf(skin->thumb_width,n->content.width);
                point.x=n->content.x+thumb*.5f+(n->content.width-thumb)*.25f;
            }
            if (frames == 0) {
                // Press outside, release inside, and focus loss during capture
                // are not clicks even when queued in a single render frame.
                SDL_Event lost{};
                lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
                ok = deliver(ex::ui_button_event({-1, -1}, true)) &&
                     deliver(ex::ui_button_event(point, false)) &&
                     deliver(ex::ui_button_event(point, true)) && deliver(lost) &&
                     deliver(ex::ui_button_event(point, false)) && demo.count == 0;
            }
            ok=ok&&deliver(ex::ui_button_event(point,true))&&deliver(ex::ui_button_event(point,false));
            if(frames==2)ok=ok&&!enabled(demo)&&fabsf(exposure(demo)-.65f)<.001f;
            if(frames==4)ok=ok&&enabled(demo)&&fabsf(exposure(demo)-.25f)<.001f;
        }else if(smoke&&frames==5){
            SDL_Event arrow{};arrow.type=SDL_EVENT_KEY_DOWN;arrow.key.key=SDLK_RIGHT;
            ok=deliver(arrow)&&fabsf(exposure(demo)-.30f)<.001f;
        }else if(smoke&&frames==6){
            const auto *n=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.name_field,demo.ids.computed));
            const UiPoint point{n->rect.x+n->rect.width*.5f,n->rect.y+n->rect.height*.5f};
            SDL_Event select{};select.type=SDL_EVENT_KEY_DOWN;select.key.key=SDLK_A;select.key.mod=SDL_KMOD_CTRL;
            SDL_Event text{};text.type=SDL_EVENT_TEXT_INPUT;text.text.text="Rune /\xD0\x90  Beta";
            SDL_Event home{};home.type=SDL_EVENT_KEY_DOWN;home.key.scancode=SDL_SCANCODE_HOME;
            SDL_Event word{};word.type=SDL_EVENT_KEY_DOWN;word.key.scancode=SDL_SCANCODE_RIGHT;word.key.mod=SDL_KMOD_CTRL;
            SDL_Event extend=word;extend.key.mod=SDL_Keymod(SDL_KMOD_CTRL|SDL_KMOD_SHIFT);
            SDL_Event erase=word;erase.key.scancode=SDL_SCANCODE_DELETE;
            SDL_Event back=word;back.key.scancode=SDL_SCANCODE_BACKSPACE;
            SDL_Event submit{};submit.type=SDL_EVENT_KEY_DOWN;submit.key.key=SDLK_KP_ENTER;
            ok=deliver(ex::ui_button_event(point,true))&&deliver(ex::ui_button_event(point,false))&&deliver(select)&&deliver(text)&&
                deliver(home)&&deliver(word)&&deliver(word)&&deliver(extend)&&deliver(erase)&&!strcmp(demo.name,"Rune /Beta")&&
                deliver(erase)&&!strcmp(demo.name,"Rune /")&&deliver(back)&&!strcmp(demo.name,"Rune ");
            text.text.text="\xD0\x90";
            ok=ok&&deliver(text)&&deliver(submit)&&!strcmp(demo.name,"Rune \xD0\x90")&&
                static_cast<const TextField *>(ecs_get_const(demo.world,demo.name_field,demo.ids.text_field))->submitted;
            if(ok)puts("UI demo: SDL Ctrl+word selection/deletion and keypad Enter PASS");
            SDL_Event undo{};undo.type=SDL_EVENT_KEY_DOWN;undo.key.scancode=SDL_SCANCODE_Z;undo.key.mod=SDL_KMOD_CTRL;
            SDL_Event redo=undo;redo.key.mod=SDL_Keymod(SDL_KMOD_CTRL|SDL_KMOD_SHIFT);
            ok=ok&&deliver(undo)&&!strcmp(demo.name,"Rune ")&&deliver(undo)&&!strcmp(demo.name,"Rune /")&&
                deliver(redo)&&!strcmp(demo.name,"Rune ")&&deliver(redo)&&!strcmp(demo.name,"Rune \xD0\x90");
            if(ok)puts("UI demo: actual SDL Ctrl+Z/Ctrl+Shift+Z restored exact UTF-8 edits PASS");
        }
        else if(smoke&&frames==7){
            const auto *n=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.radio_choices[1],demo.ids.computed));
            const UiPoint point{n->rect.x+n->rect.width*.5f,n->rect.y+n->rect.height*.5f};
            SDL_Event left{};left.type=SDL_EVENT_KEY_DOWN;left.key.key=SDLK_LEFT;
            SDL_Event right=left;right.key.key=SDLK_RIGHT;
            ok=deliver(ex::ui_button_event(point,true))&&deliver(ex::ui_button_event(point,false))&&
               selected_radio(demo)==demo.radio_choices[1]&&deliver(left)&&selected_radio(demo)==demo.radio_choices[0]&&deliver(right)&&selected_radio(demo)==demo.radio_choices[1];
        }
        else if(smoke&&frames==8){
            const auto *n=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.combo,demo.ids.computed));
            const UiPoint point{n->rect.x+n->rect.width*.5f,n->rect.y+n->rect.height*.5f};
            ok=deliver(ex::ui_button_event(point,true))&&deliver(ex::ui_button_event(point,false))&&combo_open(demo);
        }else if(smoke&&frames==9){
            SDL_Event down{};down.type=SDL_EVENT_KEY_DOWN;down.key.key=SDLK_DOWN;
            SDL_Event enter=down;enter.key.key=SDLK_RETURN;
            ok=deliver(down)&&combo_selected(demo)==demo.combo_options[0]&&deliver(enter)&&
                !combo_open(demo)&&combo_selected(demo)==demo.combo_options[2]&&ui_tree_focused(tree)==demo.combo;
        }else if(smoke&&frames==10){
            SDL_Event enter{};enter.type=SDL_EVENT_KEY_DOWN;enter.key.key=SDLK_RETURN;
            ok=deliver(enter)&&combo_open(demo);
        }
        else if(smoke&&frames==11){
            SDL_Event escape{};escape.type=SDL_EVENT_KEY_DOWN;escape.key.key=SDLK_ESCAPE;
            ok=combo_open(demo)&&combo_selected(demo)==demo.combo_options[2]&&deliver(escape)&&!combo_open(demo)&&ui_tree_focused(tree)==demo.combo;
        }else if(smoke&&frames==12){
            const auto *n=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.list,demo.ids.computed));
            SDL_Event wheel{};wheel.type=SDL_EVENT_MOUSE_WHEEL;wheel.wheel.y=-3;
            wheel.wheel.mouse_x=n->content.x+10;wheel.wheel.mouse_y=n->content.y+10;
            ok=deliver(wheel);
        }else if(smoke&&frames==13){
            const auto *r=static_cast<const VirtualRow *>(ecs_get_const(demo.world,demo.row_nodes[0],demo.ids.virtual_row));
            const auto *n=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.row_nodes[0],demo.ids.computed));
            const UiPoint point{n->content.x+n->content.width*.5f,fmaxf(n->rect.y,n->clip.y)+2};
            SDL_Event end{};end.type=SDL_EVENT_KEY_DOWN;end.key.key=SDLK_END;
            ok=r->item>0&&deliver(ex::ui_button_event(point,true))&&deliver(ex::ui_button_event(point,false))&&deliver(end);
        }else if(smoke&&frames==14){
            const auto focus=ui_tree_focused(tree);
            const auto *r=static_cast<const VirtualRow *>(ecs_get_const(demo.world,focus,demo.ids.virtual_row));
            SDL_Event enter{};enter.type=SDL_EVENT_KEY_DOWN;enter.key.key=SDLK_RETURN;
            ok=r&&r->item==demo_items-1&&deliver(enter)&&demo.selected==demo_items-1;
        }
        if(smoke&&frames==15){
            const auto *n=static_cast<const ComputedNode *>(ecs_get_const(demo.world,demo.inc,demo.ids.computed));
            SDL_Event motion{};motion.type=SDL_EVENT_MOUSE_MOTION;
            motion.motion.x=n->rect.x+n->rect.width*.5f;motion.motion.y=n->rect.y+n->rect.height*.5f;
            SDL_Event gained{};gained.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
            ok=deliver(gained)&&deliver(motion)&&dispatch(ex::ui_snapshot(input_state))&&!ui_tree_tooltip(tree).generation;
            SDL_Delay(375); // real elapsed hover, not a synthetic timestamp
        }
        if (!ok || !dispatch(ex::ui_snapshot(input_state)) ||
            !layout_demo(viewport) ||
            ui_begin(ctx, viewport, ex::ui_snapshot(input_state)) != UI_OK ||
            ui_tree_draw(tree, ctx) != TREE_OK || ui_end(ctx) != UI_OK)
            break;
        UiDrawData data{};
        if (ui_draw_data(ctx, &data) != UI_OK)
            break;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        if (!ui_gl_draw(&render, data, w, h, {0, 0, pw, ph}, &error))
            break;
        if(scrollbar_smoke&&frames==2){success=capture(pw,ph,capture_path,&error);break;}
        if(preedit_smoke){
            if(frames==0&&!capture(pw,ph,capture_path,&error))break;
            if(frames==2){success=!ui_tree_preedit_active(tree)&&!strcmp(demo.name,"Rune \xd0\x96");
                if(success)puts("UI demo: SDL editing/commit/cancel/undo and GL preview PASS");
                break;}
        }
        if(wrap_smoke){
            success=ui_tree_tooltip(tree)==demo.inc&&verify_wrap_smoke(demo,data)&&capture(pw,ph,capture_path,&error);
            break;
        }
        if(popup_smoke){
            if(frames==0&&!capture(pw,ph,capture_path,&error))break;
            if(frames==2){
                success=!combo_open(demo)&&combo_selected(demo)==demo.combo_options[2]&&ui_tree_focused(tree)==demo.combo;
                if(success)puts("UI demo: actual relocated option click, selection and keyboard dismiss PASS");
                break;
            }
        }
        if(focus_scroll_smoke){
            success=ui_tree_focused(tree)==demo.name_field&&capture(pw,ph,capture_path,&error);
            break;
        }
        if (smoke && frames == 15) {
            success = ui_tree_tooltip(tree)==demo.inc&&!combo_open(demo)&&demo.selected==demo_items-1&&combo_selected(demo)==demo.combo_options[2]&&selected_radio(demo)==demo.radio_choices[1] && demo.count == 1 && enabled(demo) && fabsf(exposure(demo)-.30f)<.001f && !strcmp(demo.name,"Rune \xD0\x90") &&
                      capture(pw, ph, capture_path, &error);
            printf("ECS UI: nodes=%u vertices=%u commands=%u clicks=%u enabled=%d exposure=%.2f name=%s combo=%s item=%u/%u tooltip=%d\n",
                   ui_tree_stats(tree).nodes, data.vertex_count, data.command_count, demo.count, enabled(demo),
                   exposure(demo),demo.name,combo_selected(demo)==demo.combo_options[2]?"High":"other",demo.selected+1,demo_items,ui_tree_tooltip(tree)==demo.inc);
            break;
        }
        if (!smoke && capture_path && frames == 0 && !capture(pw, ph, capture_path, &error))
            break;
        if (!window_present(window, &we)) {
            fprintf(stderr, "%s\n", we.message);
            break;
        }
        ++frames;
        if (!smoke) {
            uint64_t elapsed = SDL_GetTicksNS() - start;
            if (elapsed < 16666667)
                SDL_DelayPrecise(16666667 - elapsed);
        } else if (frames > 16)
            break;
    }
    if (!smoke && !running)
        success = true;
    if (!success && error.message[0])
        fprintf(stderr, "%s\n", error.message);
    ui_tree_destroy(tree);
    ecs_destroy(demo.world);
    ui_text_history_destroy(demo.name_history);
    ui_destroy(ctx);
    ui_gl_destroy(&render);
    texture_destroy(&font_texture);
    window_close(&window);
    ui_font_destroy(&atlas);
    return success ? 0 : 1;
}
