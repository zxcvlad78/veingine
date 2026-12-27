#include "word_edit_fixture.hpp"
#include "clipboard_fixture.hpp"
#include "veingine/ui/context.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/ui/interaction.hpp"
#include "veingine/ui/layout.hpp"
#include "veingine/ui/widgets.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
using namespace veingine::ui;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "UI: %s\n", label);
        exit(1);
    }
}
// Fixture style, deliberately supplied by the test rather than engine defaults.
static constexpr UiStyle fixture_style{{0, 0, 0, 1},
                                       {.2f, .2f, .2f, 1},
                                       {.3f, .3f, .3f, 1},
                                       {.4f, .4f, .4f, 1},
                                       {1, 1, 1, 1},
                                       {1, 1, 1, 1},
                                       {0, 1, 1, 1},
                                       8,
                                       1,
                                       6};
static const UiGlyph glyphs[] = {{63, 5, 8, 0, 7, 6, {0, 0, .1f, .1f}},
                                 {0x410, 5, 8, 0, 7, 6, {.1f, 0, .1f, .1f}}};
static const UiFont font{glyphs, 2, 12, 9, 1, 63};
static UiInput input(float x = 0, float y = 0, bool down = false, bool press = false, bool release = false,
                     uint32_t keys = 0, const char *text = nullptr) {
    return {{x, y}, 0, down, press, release, keys, text, text ? strlen(text) : 0};
}
static void lifecycle() {
    check(!ui_create({5, 1, 2, 1, fixture_style}), "invalid config");
    auto *c = ui_create({4096, 256, 8, 1, fixture_style});
    check(c, "create");
    size_t allocated = ui_stats(c).allocated_bytes;
    UiDrawData d{};
    check(ui_draw_data(c, &d) == UI_FRAME_STATE, "no initial frame");
    check(ui_begin(c, {0, 0, 100, 100}, input()) == UI_OK, "begin");
    const UiColor red{1, 0, 0, 1};
    check(ui_fill(c, {0, 0, 10, 10}, red) && ui_fill(c, {10, 0, 10, 10}, red), "rect fills");
    check(ui_push_clip(c, {0, 0, 20, 20}), "clip push");
    check(ui_fill(c, {50, 50, 5, 5}, red) && ui_fill(c, {2, 2, 5, 5}, red), "culled and visible");
    check(ui_pop_clip(c), "clip pop");
    check(ui_layout_begin(c, {0, 0, 50, 50}, UI_VERTICAL, 2), "layout begin");
    auto first = ui_layout_next(c, 10), second = ui_layout_next(c, 15);
    check(first.y == 0 && second.y == 12 && ui_layout_remaining(c) == 21, "layout placement");
    check(ui_layout_end(c), "layout end");
    check(ui_end(c) == UI_OK && ui_draw_data(c, &d) == UI_OK && d.vertex_count == 18 &&
              d.command_count == 2 && d.commands[0].count == 12 && d.commands[1].first == 12 &&
              d.commands[1].clip.width == 20,
          "batched command stream");
    check(ui_stats(c).allocated_bytes == allocated, "no growth");
    check(ui_begin(c, {0, 0, 100, 100}, input()) == UI_OK && ui_push_clip(c, {0, 0, 2, 2}) &&
              ui_end(c) == UI_FRAME_STATE && ui_draw_data(c, &d) == UI_FRAME_STATE,
          "unbalanced clip rejects frame");
    ui_destroy(c);
    c = ui_create({6, 1, 2, 1, fixture_style});
    check(c && ui_begin(c, {0, 0, 10, 10}, input()) == UI_OK && ui_fill(c, {0, 0, 4, 4}, red) &&
              !ui_fill(c, {4, 0, 4, 4}, red) && ui_end(c) == UI_LIMIT && ui_draw_data(c, &d) == UI_LIMIT &&
              d.vertex_count == 0,
          "bounded vertices no partial publish");
    ui_destroy(c);
    c = ui_create({12, 1, 2, 1, fixture_style});
    check(c && ui_begin(c, {0, 0, 10, 10}, input()) == UI_OK && ui_fill(c, {0, 0, 4, 4}, red) &&
              !ui_image(c, {4, 0, 4, 4}, {0, 0, 1, 1}, 2, red) && ui_end(c) == UI_LIMIT,
          "bounded commands");
    ui_destroy(c);
}
static void projected_primitives(){
    auto *c=ui_create({64,4,4,1,fixture_style});
    UiDrawData d{};const UiColor green{0,1,0,1};
    const UiPoint diamond[]{{20,5},{35,20},{20,35},{5,20}};
    check(c&&ui_begin(c,{0,0,100,100},input())==UI_OK&&ui_quad(c,diamond,green)&&
          ui_line(c,{10,10},{20,20},2,green)&&ui_line(c,{200,200},{300,300},2,green)&&
          ui_end(c)==UI_OK&&ui_draw_data(c,&d)==UI_OK&&d.vertex_count==12&&d.command_count==1,
          "projected quad and line share solid batch, clipped outside");
    check(d.vertices[0].position[0]==20&&d.vertices[0].position[1]==5&&
          d.vertices[6].position[0]<10&&d.vertices[7].position[1]>20,"non-axis-aligned coordinates and caps");
    check(ui_begin(c,{0,0,100,100},input())==UI_OK&&!ui_line(c,{0,0},{1,1},-1,green)&&ui_end(c)==UI_INVALID,
          "negative width rejects frame");
    ui_destroy(c);
}
static void atlas_frame(){
    auto *c=ui_create({4096,16,8,1,fixture_style});
    Frame f{};f.texture=2;f.border=10;
    f.center={0,0,.1f,.1f};f.horizontal={.1f,0,.1f,.1f};f.vertical={.2f,0,.1f,.1f};
    f.top_left={.3f,0,.1f,.1f};f.top_right={.4f,0,.1f,.1f};f.bottom_left={.5f,0,.1f,.1f};f.bottom_right={.6f,0,.1f,.1f};
    UiDrawData d{};
    check(c&&ui_begin(c,{0,0,100,100},input())==UI_OK&&ui_frame(c,{0,0,95,80},f)&&
          ui_end(c)==UI_OK&&ui_draw_data(c,&d)==UI_OK&&d.command_count==1&&d.vertex_count==66,
          "frame center, tiled rails, four corners share texture batch");
    check(d.vertices[12].uv[0]==f.horizontal.x&&d.vertices[13].uv[0]<f.horizontal.x+f.horizontal.width,
          "partial rail samples cropped UV, not stretched tile");
    check(ui_begin(c,{0,0,100,100},input())==UI_OK&&ui_frame(c,{10,20,6,4},f)&&
          ui_end(c)==UI_OK&&ui_draw_data(c,&d)==UI_OK&&d.vertex_count==42,"small frame scales uniformly");
    for(uint32_t i=0;i<d.vertex_count;++i)check(d.vertices[i].position[0]>=10&&d.vertices[i].position[0]<=16&&
          d.vertices[i].position[1]>=20&&d.vertices[i].position[1]<=24,"small frame never exceeds box");
    check(ui_begin(c,{0,0,20,20},input())==UI_OK&&ui_push_clip(c,{0,0,3,3})&&
          ui_frame(c,{-1000000,0,2000000,100},f)&&ui_pop_clip(c)&&ui_end(c)==UI_OK&&
          ui_draw_data(c,&d)==UI_OK&&d.vertex_count<=18&&d.commands[0].clip.width==3,
          "clipped large rectangle emits only visible rails");
    check(ui_begin(c,{0,0,20,20},input())==UI_OK&&ui_frame(c,{0,0,0,4},f)&&
          ui_end(c)==UI_OK&&ui_draw_data(c,&d)==UI_OK&&d.vertex_count==0,"zero-size valid no-op");
    f.border=-1;
    check(ui_begin(c,{0,0,20,20},input())==UI_OK&&!ui_frame(c,{0,0,20,20},f)&&
          ui_end(c)==UI_INVALID&&ui_draw_data(c,&d)==UI_INVALID&&d.vertex_count==0,"invalid frame no publish");
    f.border=.000001f;
    check(ui_begin(c,{0,0,20,20},input())==UI_OK&&!ui_frame(c,{0,0,20,20},f)&&
          ui_end(c)==UI_LIMIT&&ui_draw_data(c,&d)==UI_LIMIT&&d.vertex_count==0,"bounded rail geometry");
    ui_destroy(c);
}
static void interaction() {
    auto *c = ui_create({4096, 256, 8, 1, fixture_style});
    check(c, "create interactions");
    UiRect button{0, 0, 50, 30};
    UiId id = ui_id("button"), other = ui_id("other");
    check(id && other && id != other, "id");
    check(ui_begin(c, {0, 0, 100, 100}, input(10, 10, true, true)) == UI_OK &&
              !ui_button(c, id, button, font, "OK") && ui_active(c) == id && ui_end(c) == UI_OK,
          "press captures");
    check(ui_begin(c, {0, 0, 100, 100}, input(10, 10, false, false, true)) == UI_OK &&
              ui_button(c, id, button, font, "OK") && !ui_button(c, other, button, font, "other") &&
              ui_end(c) == UI_OK && !ui_active(c),
          "release only owner");
    bool checked = false;
    check(ui_begin(c, {0, 0, 100, 100}, input(10, 10, false, true, true)) == UI_OK &&
              ui_checkbox(c, id, button, font, "check", &checked) && checked && ui_end(c) == UI_OK,
          "fast click checkbox");
    float val = 0;
    check(ui_begin(c, {0, 0, 100, 100}, input(25, 10, true, true)) == UI_OK &&
              ui_slider(c, id, button, 0, 10, &val) && val == 5 && ui_end(c) == UI_OK,
          "slider press");
    check(ui_begin(c, {0, 0, 100, 100}, input(90, 10, true)) == UI_OK &&
              ui_slider(c, id, button, 0, 10, &val) && val == 10 && ui_end(c) == UI_OK,
          "drag outside clamps");
    check(ui_begin(c, {0, 0, 100, 100}, input(90, 10, false, false, true)) == UI_OK &&
              !ui_slider(c, id, button, 0, 10, &val) && ui_end(c) == UI_OK,
          "release slider");
    char text[8] = "abc";
    UiId edit = ui_id("edit");
    check(ui_begin(c, {0, 0, 100, 100},
                   input(10, 10, false, true, true, UI_SELECT_ALL, "\xD0\x90\xD0\x90")) == UI_OK,
          "edit begin");
    auto r = ui_text_input(c, edit, button, font, text, sizeof(text));
    check(r.changed && r.focused && !strcmp(text, "\xD0\x90\xD0\x90") && ui_end(c) == UI_OK,
          "UTF-8 select all replace");
    check(ui_begin(c, {0, 0, 100, 100}, input(0, 0, false, false, false, UI_LEFT | UI_BACKSPACE)) == UI_OK,
          "edit next");
    r = ui_text_input(c, edit, button, font, text, sizeof(text));
    check(r.changed && !strcmp(text, "\xD0\x90") && ui_end(c) == UI_OK, "delete scalar not byte");
    check(ui_begin(c, {0, 0, 100, 100},
                   input(0, 0, false, false, false, UI_END, "\xF0\x9F\x98\x80\xD0\x90")) == UI_OK,
          "bounded paste begin");
    r = ui_text_input(c, edit, button, font, text, sizeof(text));
    check(r.changed && strlen(text) == 6 && ui_end(c) == UI_OK, "bounded insertion whole scalar");
    check(ui_begin(c, {0, 0, 100, 100}, input(90, 90, true, true)) == UI_OK, "outside");
    ui_text_input(c, edit, button, font, text, sizeof(text));
    check(ui_end(c) == UI_OK && ui_focused(c) == 0, "outside clears focus");
    float scroll = 0;
    UiRect content{};
    UiInput wheel = input(5, 5);
    wheel.wheel_y = -8;
    check(ui_begin(c, {0, 0, 100, 100}, wheel) == UI_OK &&
              ui_scroll_begin(c, {0, 0, 50, 50}, 200, 20, &scroll, &content) && scroll == 150 &&
              content.y == -150 && ui_scroll_end(c) && ui_end(c) == UI_OK,
          "scroll bounds");
    ui_destroy(c);
}
static void word_editing() {
    auto *c=ui_create({4096,128,8,1,fixture_style});
    check(c,"word edit context");
    const auto id=ui_id("word");
    char text[64]{};
    check(ui_text_focus(c,id)==UI_OK,"word field focus");
    auto run=[&](uint32_t keys){
        if(ui_begin(c,{0,0,100,100},input(0,0,false,false,false,keys))!=UI_OK)return false;
        const auto result=ui_text_input(c,id,{0,0,80,30},font,text,sizeof(text));
        return ui_end(c)==UI_OK&&result.focused&&!result.submitted;
    };
    word_edit_fixture::exercise(text,run,check);
    ui_destroy(c);
}
static void clipboard_editing(){
    using namespace clipboard_fixture;
    auto *c=ui_create({4096,128,8,1,fixture_style});
    check(c,"clipboard context");
    const auto id=ui_id("clipboard");
    const UiRect viewport{0,0,100,100},box{0,0,80,30};
    char text[8]="A\xD0\x90";
    State state{};auto clip=adapter(state);
    auto run=[&](uint32_t keys,const UiClipboard *provider){
        auto in=input(0,0,false,false,false,keys);
        in.clipboard=provider;
        check(ui_begin(c,viewport,in)==UI_OK,"clipboard begin");
        const auto r=ui_text_input(c,id,box,font,text,sizeof(text));
        check(ui_end(c)==UI_OK,"clipboard end");return r;
    };
    check(run(UI_PASTE,&clip).clipboard==UiClipboardResult::None&&!state.reads,"unfocused no paste");
    check(ui_text_focus(c,id)==UI_OK&&run(UI_SELECT_ALL|UI_COPY,&clip).clipboard==UiClipboardResult::Copied&&
          state.written_bytes==3&&!memcmp(state.written,text,3)&&!strcmp(text,"A\xD0\x90")&&state.writes==1,"copy exact selection");
    state.refuse_write=true;
    check(run(UI_CUT,&clip).clipboard==UiClipboardResult::Failed&&!strcmp(text,"A\xD0\x90"),"failed cut preserves text");
    state.refuse_write=false;state.throw_write=true;
    check(run(UI_CUT,&clip).clipboard==UiClipboardResult::Failed&&!strcmp(text,"A\xD0\x90"),"throwing cut preserves text");
    state.throw_write=false;
    const auto cut=run(UI_CUT,&clip);
    check(cut.clipboard==UiClipboardResult::Cut&&cut.changed&&!strlen(text)&&state.writes==4,"successful cut");
    state.source="A\n\xD0\x90\xff" "B\xF0\x9F\x98\x80";state.source_bytes=strlen(state.source);
    const auto paste=run(UI_PASTE|UI_ENTER,&clip);
    check(paste.clipboard==UiClipboardResult::Pasted&&paste.changed&&!paste.submitted&&
          !strcmp(text,"A\xD0\x90" "B")&&state.reads==1&&state.releases==1,"bounded paste does not submit");
    check(run(UI_SELECT_ALL|UI_PASTE,nullptr).clipboard==UiClipboardResult::Unavailable&&strlen(text)==4,"no provider");
    state.refuse_read=true;check(run(UI_PASTE,&clip).clipboard==UiClipboardResult::Failed&&state.releases==1,"failed read no release");
    state.refuse_read=false;state.throw_read=true;check(run(UI_PASTE,&clip).clipboard==UiClipboardResult::Failed&&state.releases==1,"throw no release");
    state.throw_read=false;state.oversize=true;check(run(UI_PASTE,&clip).clipboard==UiClipboardResult::Failed&&state.releases==2&&strlen(text)==4,"oversized provider released");
    state.oversize=false;state.source=text;state.source_bytes=strlen(text);
    check(run(UI_PASTE,&clip).clipboard==UiClipboardResult::Failed&&state.releases==3&&strlen(text)==4,"aliased provider rejected");
    state.source="\n\xff";state.source_bytes=2;
    check(run(UI_PASTE,&clip).clipboard==UiClipboardResult::Empty&&strlen(text)==4&&state.releases==4,"filtered clipboard preserves selection");
    check(run(UI_COPY|UI_CUT,&clip).clipboard==UiClipboardResult::Failed&&strlen(text)==4&&state.writes==4,"ambiguous action rejected");
    ui_destroy(c);
}
static void paste_and_scroll() {
    auto *c = ui_create({4096, 256, 8, 1, fixture_style});
    check(c, "paste/scroll context");
    const UiId id = ui_id("paste");
    const UiRect viewport{0, 0, 100, 100}, edit_box{0, 0, 80, 30};
    // Long ASCII paste inserts at the middle while preserving a trailing suffix.
    // The new implementation shifts that suffix once rather than once per byte.
    char text[4096] = "suffix";
    char incoming[2049];
    memset(incoming, 'A', sizeof(incoming) - 1);
    incoming[sizeof(incoming) - 1] = 0;
    check(ui_begin(c, viewport, input(10, 10, false, true, true, UI_HOME, incoming)) == UI_OK,
          "large paste begin");
    auto edit = ui_text_input(c, id, edit_box, font, text, sizeof(text));
    check(edit.changed && strlen(text) == 2048 + 6 && !strcmp(text + 2048, "suffix") && ui_end(c) == UI_OK,
          "large paste preserves suffix");
    for (size_t i = 0; i < 2048; ++i)
        check(text[i] == 'A', "large paste contents");
    // A selected string is retained when all incoming bytes are filtered;
    // bounded paste skips controls/bad UTF-8 but stops at a scalar that will not fit.
    char small[7] = "old";
    check(ui_begin(c, viewport, input(0, 0, false, false, false, UI_SELECT_ALL, "\n\xff")) == UI_OK,
          "invalid paste begin");
    edit = ui_text_input(c, id, edit_box, font, small, sizeof(small));
    check(!edit.changed && !strcmp(small, "old") && ui_end(c) == UI_OK, "invalid paste preserves selection");
    check(ui_begin(c, viewport,
                   input(0, 0, false, false, false, 0,
                         "A\n\xD0\x90\xff"
                         "B\xF0\x9F\x98\x80"
                         "Z")) == UI_OK,
          "mixed bounded paste begin");
    edit = ui_text_input(c, id, edit_box, font, small, sizeof(small));
    check(edit.changed &&
              !strcmp(small, "A\xD0\x90"
                             "B") &&
              ui_end(c) == UI_OK,
          "skip invalid scalars, stop before partial emoji and trailing Z");
    // A stale raw offset after content shrink must not discard the first wheel event.
    UiInput wheel = input(5, 5);
    wheel.wheel_y = 1;
    float scroll = 1000;
    UiRect content{};
    check(ui_begin(c, viewport, wheel) == UI_OK &&
              ui_scroll_begin(c, {0, 0, 50, 50}, 100, 20, &scroll, &content) && scroll == 30 &&
              content.y == -30 && ui_scroll_end(c) && ui_end(c) == UI_OK,
          "scroll consumes wheel from effective clamped offset");
    // A no-overflow or step-zero region cannot consume wheel needed by another region.
    wheel.wheel_y = -1;
    scroll = 0;
    float inert = 0;
    check(ui_begin(c, viewport, wheel) == UI_OK &&
              ui_scroll_begin(c, {0, 0, 50, 50}, 20, 20, &inert, &content) && ui_scroll_end(c) &&
              ui_scroll_begin(c, {0, 0, 50, 50}, 100, 0, &inert, &content) && ui_scroll_end(c) &&
              ui_scroll_begin(c, {0, 0, 50, 50}, 100, 20, &scroll, &content) && scroll == 20 &&
              ui_scroll_end(c) && ui_end(c) == UI_OK,
          "inert scroll regions leave wheel available");
    ui_destroy(c);
}
static void custom_control() {
    auto *c = ui_create({4096, 256, 8, 1, fixture_style});
    check(c, "custom context");
    UiRect r{0, 0, 50, 30};
    UiId id = ui_id("custom");
    check(ui_begin(c, {0, 0, 100, 100}, input(10, 10, true, true)) == UI_OK, "custom begin");
    auto state = ui_control(c, id, r);
    check(state.hovered && state.pressed && state.held && !state.clicked && ui_end(c) == UI_OK,
          "custom press capture");
    check(ui_begin(c, {0, 0, 100, 100}, input(90, 90, true)) == UI_OK, "custom drag begin");
    state = ui_control(c, id, r);
    check(!state.hovered && state.held && ui_end(c) == UI_OK, "custom drag outside");
    check(ui_begin(c, {0, 0, 100, 100}, input(90, 90, false, false, true)) == UI_OK, "custom release begin");
    state = ui_control(c, id, r);
    check(state.released && !state.clicked && ui_end(c) == UI_OK, "custom outside release");
    char text[32] = "abc";
    size_t first = 99, last = 99;
    check(ui_begin(c, {0, 0, 100, 100}, input(10, 10, false, true, true, UI_SELECT_ALL)) == UI_OK,
          "selection begin");
    auto edit = ui_text_input(c, id, r, font, text, sizeof(text));
    check(edit.focused && ui_text_selection(c, id, &first, &last) && first == 0 && last == 3 &&
              ui_end(c) == UI_OK,
          "selected byte range");
    ui_destroy(c);
}
static const UiGlyph *glyph_oracle(const UiFont &font, uint32_t cp) {
    const UiGlyph *fallback = nullptr;
    for (uint32_t i = 0; i < font.glyph_count; ++i) {
        const auto *g = font.glyphs + i;
        if (g->codepoint == cp)
            return g;
        if (font.fallback && g->codepoint == font.fallback && !fallback)
            fallback = g;
    }
    return fallback;
}
static void glyph_lookup() {
    check(!ui_font_glyph({}, 'A'), "empty font");
    const UiGlyph one[] = {{'A',5,8,0,7,6,{}}};
    const UiFont singleton{one,1,12,9,1,0};
    check(ui_font_glyph(singleton,'A')==one && !ui_font_glyph(singleton,'B'),
          "single glyph exact and absent");
    const UiGlyph duplicate[] = {{'A',5,8,0,7,6,{}},{'B',5,8,0,7,7,{}},
        {'B',5,8,0,7,37,{}},{'C',5,8,0,7,8,{}},{0x400,5,8,0,7,9,{}},
        {0x401,5,8,0,7,10,{}},{0x401,5,8,0,7,40,{}},{UINT32_MAX,5,8,0,7,11,{}}};
    const UiFont mixed{duplicate,uint32_t(sizeof(duplicate)/sizeof(*duplicate)),12,9,1,'B'};
    check(ui_font_glyph(mixed,'B')==duplicate+1 &&
          ui_font_glyph(mixed,0x401)==duplicate+5 &&
          ui_font_glyph(mixed,UINT32_MAX)==duplicate+7 &&
          ui_font_glyph(mixed,0)==duplicate+1 &&
          ui_measure_text(mixed,"BX",2).x==14,
          "first duplicate, extreme codepoint, fallback and measured geometry");

    // Independent sequential oracle over deterministic sorted custom fonts.
    // Includes dense leading runs, sparse/missing keys and duplicate runs.
    uint32_t state=0x9e3779b9;
    UiGlyph entries[384]{};
    for (uint32_t fixture=0;fixture<24;++fixture) {
        uint32_t cp=fixture+1;
        const uint32_t count=fixture+1==24?384:fixture+3;
        for(uint32_t i=0;i<count;++i) {
            state^=state<<13;state^=state>>17;state^=state<<5;
            cp+=fixture%3==0?1:fixture%3==1?state%31:i<count/3?1:state%5;
            entries[i].codepoint=cp;
        }
        const UiFont custom{entries,count,12,9,1,fixture%2?entries[count/2].codepoint:0};
        for(uint32_t query=0;query<=cp+1;++query)
            check(ui_font_glyph(custom,query)==glyph_oracle(custom,query),
                  "sorted custom font exact oracle");
    }
}
static void utf8() {
    const char text[] = "\xD0\x90\xF0\x9F\x98\x80";
    size_t off = 0;
    check(ui_utf8_next(text, 6, &off) == 0x410 && off == 2 && ui_utf8_next(text, 6, &off) == 0x1f600 &&
              off == 6,
          "decode scalars");
    const char bad[] = "\xC0\xAF";
    off = 0;
    check(ui_utf8_next(bad, 2, &off) == 0xfffd && off == 1, "reject overlong");
    const char recovery[] = {char(0xf0), char(0x9f), 'X', 0, char(0xef), char(0xbf), char(0xbd)};
    off = 0;
    check(ui_utf8_next(recovery, sizeof(recovery), &off) == 0xfffd && off == 1 &&
          ui_utf8_next(recovery, sizeof(recovery), &off) == 0xfffd && off == 2 &&
          ui_utf8_next(recovery, sizeof(recovery), &off) == 'X' && off == 3 &&
          ui_utf8_next(recovery, sizeof(recovery), &off) == 0 && off == 4 &&
          ui_utf8_next(recovery, sizeof(recovery), &off) == 0xfffd && off == 7 &&
          ui_utf8_next(recovery, sizeof(recovery), &off) == 0 && off == 7,
          "one-byte invalid recovery, literal NUL, valid replacement, EOF");

    check(ui_measure_text(font, "A\nA", 3).y == 24 && ui_measure_text(font, "A", 1).x == 6,
          "fallback measure");
    UiTextFit fit{};
    const char multi[]="A\xD0\x90" "AAAAA";
    check(ui_fit_text_line(font,multi,sizeof(multi)-1,30,&fit)&&fit.ellipsis&&fit.prefix_bytes==3&&
          fit.prefix_width==12&&fit.width==30,"ellipsized UTF-8 keeps whole multibyte scalar");
    check(ui_fit_text_line(font,multi,sizeof(multi)-1,17,&fit)&&!fit.prefix_bytes&&!fit.ellipsis&&!fit.width,
          "too-narrow suffix emits nothing");
    check(ui_fit_text_line(font,"A",1,6,&fit)&&fit.prefix_bytes==1&&!fit.ellipsis&&fit.width==6,
          "fitting label remains exact");
    check(ui_fit_text_line(font,"A\nA",3,24,&fit)&&fit.prefix_bytes==1&&fit.ellipsis&&fit.width==24,
          "single-line ellipsis stops on newline");
    check(!ui_fit_text_line(font,"A",1,-1,&fit),"invalid width rejected");
    UiWrappedLine wrap{};
    check(ui_wrap_text_line(font,"AA BB",5,18,&wrap)&&wrap.bytes==2&&wrap.consumed==3&&wrap.width==12,"wrap at actual word boundary");
    const char cyrillic[]="ААА А";
    check(ui_wrap_text_line(font,cyrillic,sizeof(cyrillic)-1,12,&wrap)&&wrap.bytes==4&&wrap.consumed==4&&wrap.width==12,"long UTF-8 word splits on full scalars");
    check(ui_wrap_text_line(font,cyrillic,sizeof(cyrillic)-1,1,&wrap)&&wrap.bytes==2&&wrap.consumed==2,"too-wide glyph still advances a full scalar");
    check(ui_wrap_text_line(font,"A\r\nB",4,18,&wrap)&&wrap.bytes==1&&wrap.consumed==3,"CRLF is one physical line break");
    check(ui_wrap_text_line(font,"AA   B",6,24,&wrap)&&wrap.bytes==2&&wrap.consumed==5&&wrap.width==12,"multiple word separators consumed together");
    check(!ui_wrap_text_line(font,"A",1,0,&wrap),"invalid wrap width refused");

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
static void benchmark() {
    constexpr uint32_t count = 10000, rounds = 101, warmup = 10;
    auto *c = ui_create({count * 6, 64, 4, 1, fixture_style});
    check(c, "benchmark context");
    size_t bytes = ui_stats(c).allocated_bytes;
    uint64_t time[rounds]{};
    for (uint32_t r = 0; r < rounds + warmup; ++r) {
        auto start = ns();
        check(ui_begin(c, {0, 0, 1000, 1000}, input()) == UI_OK, "benchmark begin");
        for (uint32_t i = 0; i < count; ++i)
            check(ui_fill(c, {float(i % 100) * 10, float(i / 100) * 10, 10, 10}, {1, 1, 1, 1}),
                  "benchmark quad");
        UiDrawData d{};
        check(ui_end(c) == UI_OK && ui_draw_data(c, &d) == UI_OK && d.vertex_count == count * 6 &&
                  d.command_count == 1,
              "benchmark one batch");
        if (r >= warmup)
            time[r - warmup] = ns() - start;
    }
    qsort(time, rounds, sizeof(uint64_t), compare);
    check(ui_stats(c).allocated_bytes == bytes, "benchmark memory invariant");
    printf("UI %u rectangles: p50 %.3f ms, p95 %.3f ms; %zu bytes, 1 command, no frame allocation\n", count,
           time[rounds / 2] / 1e6, time[(rounds * 95 + 99) / 100 - 1] / 1e6, bytes);
    ui_destroy(c);
}
static void malformed_font_metrics() {
    const UiRect viewport{0, 0, 100, 100};
    const UiColor white{1, 1, 1, 1};
    auto *ctx = ui_create({4096, 256, 8, 1, fixture_style});
    check(ctx, "font validation context");
    UiFont bad = font;
    bad.line_height = 0;
    check(ui_measure_text(bad, "A", 1).y == 0, "invalid line height rejected");
    bad = font;
    bad.glyphs = nullptr;
    check(ui_measure_text(bad, "A", 1).y == 0 && ui_begin(ctx, viewport, {}) == UI_OK &&
              !ui_text(ctx, bad, {0, 0}, "A", 1, white) && ui_end(ctx) == UI_INVALID,
          "nonzero glyph count without storage rejected");
    UiGlyph glyph = glyphs[0];
    bad = {&glyph, 1, 12, 9, 1, 63};
    glyph.width = NAN;
    check(ui_measure_text(bad, "?", 1).y == 0 && ui_begin(ctx, viewport, {}) == UI_OK &&
              !ui_text(ctx, bad, {0, 0}, "?", 1, white) && ui_end(ctx) == UI_INVALID,
          "NaN dimension cannot silently suppress glyph");
    glyph = glyphs[0];
    glyph.advance = FLT_MAX;
    check(ui_measure_text(bad, "??", 2).y == 0, "overflowing text extent rejected");
    bad = font;
    bad.nominal_size = NAN;
    check(ui_measure_text(bad, "A", 1).y == 0, "invalid nominal font scale rejected");
    ui_destroy(ctx);
}
static void kerning_layout(){
    const UiGlyph g[]={{'.',3,8,0,7,3,{}},{'?',7,8,0,7,10,{}},
                       {'A',7,8,0,7,10,{}},{'V',7,8,0,7,10,{}}};
    const UiKerningPair pairs[]={{'?', 'V', -2},{'A','V',-4},{'V','A',2}};
    UiFont f{g,4,12,9,1,'?',0,pairs,3};
    check(ui_measure_text(f,"AV",2).x==16&&ui_measure_text(f,"VA",2).x==22&&
          ui_measure_text(f,"A\nV",3).x==10&&ui_measure_text(f,"A\rV",3).x==16&&
          ui_measure_text(f,"XV",2).x==18,"pair width, newline, CR and resolved fallback");
    UiTextFit fit{};
    check(ui_fit_text_line(f,"AV",2,16,&fit)&&!fit.ellipsis&&fit.width==16&&fit.prefix_bytes==2,
          "kerning exact fit");
    check(ui_fit_text_line(f,"AVA",3,25,&fit)&&fit.ellipsis&&fit.prefix_bytes==2&&fit.width==25,
          "fitted prefix plus independent suffix");
    UiWrappedLine wrap{};
    check(ui_wrap_text_line(f,"AVA",3,16,&wrap)&&wrap.bytes==2&&wrap.consumed==2&&wrap.width==16,
          "pair wrap uses same geometry");
    auto *c=ui_create({4096,256,8,1,fixture_style});
    UiDrawData d{};const UiColor white{1,1,1,1};
    check(c&&ui_begin(c,{0,0,100,100},input())==UI_OK&&
          ui_text_scaled(c,f,{10,10},"AV\nVA",5,white,2)&&ui_end(c)==UI_OK&&
          ui_draw_data(c,&d)==UI_OK&&d.vertex_count==24,"kerned draw");
    check(d.vertices[0].position[0]==10&&d.vertices[6].position[0]==22&&
          d.vertices[12].position[0]==10&&d.vertices[18].position[0]==34&&
          d.vertices[12].position[1]-d.vertices[0].position[1]==24,"signed adjustments and newline reset");
    const float click=fixture_style.padding+14;
    char text[8]="AV";
    check(ui_begin(c,{0,0,100,100},input(click,15,false,true,true,0,"A"))==UI_OK&&
          ui_text_input(c,ui_id("kerned"),{0,0,80,40},f,text,sizeof(text)).changed&&
          !strcmp(text,"AVA")&&ui_end(c)==UI_OK,"pointer caret uses kerned midpoint");
    UiKerningPair invalid{'A','V',-11};f.kerning=&invalid;f.kerning_count=1;
    check(ui_measure_text(f,"AV",2).y==0&&!ui_fit_text_line(f,"AV",2,100,&fit)&&
          !ui_wrap_text_line(f,"AV",2,100,&wrap),"nonmonotonic external pair refused");
    check(ui_begin(c,{0,0,100,100},input())==UI_OK&&!ui_text(c,f,{0,0},"AV",2,white)&&
          ui_end(c)==UI_INVALID,"invalid pair cannot publish draw stream");
    ui_destroy(c);
}
static void native_kerning(const char *path,const uint8_t *bytes,size_t size,UiFontConfig cfg){
    cfg.path=path;
    cfg.max_kerning_queries=uint64_t(cfg.max_glyphs)*cfg.max_glyphs;
    cfg.max_kerning_pairs=uint32_t(cfg.max_kerning_queries);
    UiFontAtlas file{},memory{};
    check(ui_font_build(&file,cfg)==UI_OK&&ui_font_build_memory(&memory,bytes,size,cfg)==UI_OK,
          "native kerning file and memory");
    FT_Library lib{};FT_Face face{};
    check(!FT_Init_FreeType(&lib)&&!FT_New_Face(lib,path,0,&face)&&
          !FT_Set_Pixel_Sizes(face,0,cfg.pixel_height),"independent native kerning oracle");
    check(file.font.glyph_count==memory.font.glyph_count&&file.font.kerning_count==memory.font.kerning_count,
          "native pair counts match");
    uint32_t count=0;
    for(uint32_t l=0;l<file.font.glyph_count;++l)for(uint32_t r=0;r<file.font.glyph_count;++r){
        const auto left=file.font.glyphs[l].codepoint,right=file.font.glyphs[r].codepoint;
        FT_Vector delta{};
        check(!FT_Get_Kerning(face,FT_Get_Char_Index(face,left),FT_Get_Char_Index(face,right),
                              FT_KERNING_DEFAULT,&delta),"native kerning query");
        const float expected=float(delta.x)/64;
        check(ui_font_kerning(file.font,left,right)==expected&&ui_font_kerning(memory.font,left,right)==expected,
              "all native kerning pairs exact");
        count+=delta.x!=0;
    }
    check(count==file.font.kerning_count,"sparse native table exact");
    if(FT_HAS_KERNING(face)){
        UiFontAtlas rejected{};
        cfg.max_kerning_queries=uint64_t(file.font.glyph_count)*file.font.glyph_count-1;
        check(ui_font_build(&rejected,cfg)==UI_LIMIT&&!rejected.pixels&&!rejected.font.glyphs&&
              !rejected.font.kerning,"query budget rollback");
        cfg.max_kerning_queries++;
        if(count>1){
            cfg.max_kerning_pairs=count-1;
            check(ui_font_build(&rejected,cfg)==UI_LIMIT&&!rejected.pixels&&!rejected.font.glyphs&&
                  !rejected.font.kerning,"pair budget rollback");
            cfg.max_kerning_pairs=count;
            check(ui_font_build(&rejected,cfg)==UI_OK&&rejected.font.kerning_count==count,
                  "exact pair budget accepted");
            ui_font_destroy(&rejected);
        }
    }
    cfg.max_kerning_pairs=0;
    check(ui_font_build(&file,cfg)==UI_INVALID,"live atlas rejected");
    UiFontAtlas empty{};
    check(ui_font_build(&empty,cfg)==UI_INVALID&&!empty.pixels,"incomplete budgets refused");
    FT_Done_Face(face);FT_Done_FreeType(lib);
    const auto *pairs=file.font.kerning;
    ui_font_release_pixels(&file);
    check(file.font.kerning==pairs&&file.font.kerning_count==count,"pixels release keeps pairs");
    printf("Native kerning: %u glyphs, %u pairs, %zu bytes, AV adjustment %.3f\n",
           file.font.glyph_count,count,size_t(count)*sizeof(UiKerningPair),ui_font_kerning(file.font,'A','V'));
    ui_font_destroy(&file);ui_font_destroy(&memory);
    check(!file.font.kerning&&!memory.font.kerning,"destroy clears kerning metadata");
}
static void font_test(const char *path) {
    const UiCodepointRange ranges[] = {{32, 126}, {0x410, 0x44f}};
    UiFontAtlas atlas{};
    check(ui_font_build(&atlas, {path, 18, 8, 8, 200, ranges, 2, '?'}) == UI_LIMIT && !atlas.pixels &&
              !atlas.font.glyphs,
          "small atlas failure atomic");
    const UiCodepointRange invalid[] = {{32, 126}, {100, 130}};
    check(ui_font_build(&atlas, {path, 18, 512, 256, 200, invalid, 2, '?'}) == UI_INVALID,
          "overlap ranges rejected");
    check(ui_font_build(&atlas, {path, 18, 512, 256, 200, ranges, 2, '?'}) == UI_OK && atlas.pixels &&
              atlas.font.glyph_count > 95,
          "real font build");
    FILE *source = fopen(path, "rb");
    check(source && fseek(source, 0, SEEK_END) == 0, "font fixture seek");
    const long length = ftell(source);
    check(length > 0 && fseek(source, 0, SEEK_SET) == 0, "font fixture length");
    auto *bytes = static_cast<uint8_t *>(malloc(size_t(length)));
    check(bytes && fread(bytes, 1, size_t(length), source) == size_t(length) && fclose(source) == 0,
          "font fixture bytes");
    UiFontConfig cfg{nullptr, 18, 512, 256, 200, ranges, 2, '?'};
    UiFontAtlas memory{};
    const uint8_t invalid_bytes[] = {0, 1, 2, 3};
    check(ui_font_build_memory(&memory, nullptr, 4, cfg) == UI_INVALID &&
              ui_font_build_memory(&memory, invalid_bytes, 0, cfg) == UI_INVALID &&
              ui_font_build_memory(&memory, invalid_bytes, sizeof(invalid_bytes), cfg) == UI_FONT_ERROR &&
              !memory.pixels && !memory.font.glyphs,
          "invalid memory source leaves atlas reset");
    check(ui_font_build_memory(&memory, bytes, size_t(length), cfg) == UI_OK &&
              memory.font.glyph_count == atlas.font.glyph_count && memory.width == atlas.width &&
              memory.height == atlas.height && memory.font.line_height == atlas.font.line_height &&
              !memcmp(memory.pixels, atlas.pixels, size_t(atlas.width) * atlas.height),
          "memory rasterization matches direct font");
    const auto *memory_pixels = memory.pixels;
    check(ui_font_build_memory(&memory, bytes, size_t(length), cfg) == UI_INVALID &&
              memory.pixels == memory_pixels,
          "live atlas rebuild rejected without mutation");
    native_kerning(path,bytes,size_t(length),cfg);
    memset(bytes, 0, size_t(length));
    free(bytes);
    check(ui_font_glyph(memory.font, 0x410)->codepoint == 0x410 &&
              ui_measure_text(memory.font, "ABC", 3).x == ui_measure_text(atlas.font, "ABC", 3).x &&
              !memcmp(memory.pixels, atlas.pixels, size_t(atlas.width) * atlas.height),
          "memory atlas independent of source lifetime");
    ui_font_destroy(&memory);
    check(!memory.pixels && !memory.font.glyphs && !memory.width, "memory atlas destroyed");
    check(atlas.pixels[0] == 255 && atlas.pixels[1] == 0 &&
              ui_font_glyph(atlas.font, 0x410)->codepoint == 0x410,
          "atlas white texel/Cyrillic");
    bool coverage = false;
    for (size_t i = 1; i < size_t(atlas.width) * atlas.height; ++i)
        coverage |= atlas.pixels[i] > 0;
    check(coverage, "one-byte atlas coverage");
    const auto *meta = atlas.font.glyphs;
    ui_font_release_pixels(&atlas);
    check(!atlas.pixels && atlas.font.glyphs == meta && ui_measure_text(atlas.font, "ABC", 3).x > 0,
          "release CPU atlas retains metrics");
    ui_font_destroy(&atlas);
    check(!atlas.font.glyphs && !atlas.pixels, "destroy clears handle");
    puts("FreeType atlas tests passed");
}
int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--font-test")) {
        font_test(argv[2]);
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--benchmark")) {
        benchmark();
        return 0;
    }
    check(argc == 1, "args");
    lifecycle();projected_primitives();atlas_frame();
    interaction();
    paste_and_scroll();clipboard_editing();word_editing();
    custom_control();
    glyph_lookup();
    kerning_layout();
    utf8();
    malformed_font_metrics();
    puts("UI core tests passed");
}
