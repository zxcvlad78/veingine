#include "veingine/graphics/device.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/ui/box.hpp"
#include "veingine/ui/context.hpp"
#include "veingine/ui/tree.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ui_gl/renderer.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
using namespace veingine::ui;
using namespace veingine::ui_gl;
using namespace veingine::graphics;
using namespace veingine::platform;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "UI GL: %s\n", label);
        exit(1);
    }
}
int main() {
    Window w{};
    WindowError we{};
    RenderError e{};
    check(window_open(&w, {"UI test", 128, 128, 3, 3, 0, true, false}, &we), we.message);
    RenderTarget target{};
    Texture white{};
    unsigned char rgba[]{255, 255, 255, 255};
    check(target_create(&target, 128, 128, true, false, TextureFilter::nearest, &e), e.message);
    check(texture_create(&white, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, rgba, &e), e.message);
    UiGlRenderer r{};
    check(ui_gl_create(&r, &e), e.message);
    auto *c = ui_create({4096, 8, 4, white.id, UiStyle{}});
    check(c, "create");
    UiInput input{};
    check(ui_begin(c, {0, 0, 64, 64}, input) == UI_OK && ui_push_clip(c, {0, 0, 32, 32}) &&
              ui_fill(c, {0, 0, 64, 64}, {1, 0, 0, .5f}) && ui_pop_clip(c) && ui_end(c) == UI_OK,
          "frame");
    UiDrawData data{};
    check(ui_draw_data(c, &data) == UI_OK, "data");
    target_bind(&target);
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    glCullFace(GL_BACK);
    // Emulate preceding depth-only/stencil/wireframe pipeline state.
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_NEVER, 0, ~0u);
    glEnable(GL_RASTERIZER_DISCARD);
    glEnable(GL_COLOR_LOGIC_OP);
    glLogicOp(GL_CLEAR);
    GLuint sampler{};
    glGenSamplers(1, &sampler);
    glBindSampler(0, sampler);
    check(ui_gl_draw(&r, data, 64, 64, {0, 0, 128, 128}, &e), e.message);
    unsigned char px[4]{};
    check(read_rgba({32, 96, 1, 1}, px, 4, &e) && px[0] >= 126 && px[0] <= 129 && px[2] >= 126 &&
              px[2] <= 129 && px[3] == 255,
          "alpha, culling, HiDPI upper-left");
    GLint bound_sampler{}, polygon[2]{};
    GLboolean write_mask[4]{};
    glGetIntegerv(GL_SAMPLER_BINDING, &bound_sampler);
    glGetIntegerv(GL_POLYGON_MODE, polygon);
    glGetBooleanv(GL_COLOR_WRITEMASK, write_mask);
    // Core profile sets both faces together; the active NVIDIA driver writes
    // only the first entry. The pixel check above verifies filled geometry.
    check(!bound_sampler && polygon[0] == GL_FILL && write_mask[0] &&
              write_mask[1] && write_mask[2] && write_mask[3] && !glIsEnabled(GL_STENCIL_TEST) &&
              !glIsEnabled(GL_RASTERIZER_DISCARD) && !glIsEnabled(GL_COLOR_LOGIC_OP),
          "UI establishes its raster and sampling state");
    glDeleteSamplers(1, &sampler);
    check(read_rgba({32, 32, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "bottom outside clip");
    check(read_rgba({96, 96, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "right outside clip");
    check(r.capacity >= data.vertex_count * sizeof(UiVertex), "frame VBO capacity");
    check(data.command_count == 1, "single clip fixture");
    UiCommand zero_width = data.commands[0];
    zero_width.clip = {.25f, 0, 0, 32};
    UiDrawData empty = data;
    empty.commands = &zero_width;
    glClear(GL_COLOR_BUFFER_BIT);
    check(ui_gl_draw(&r, empty, 64, 64, {0, 0, 128, 128}, &e), e.message);
    check(read_rgba({0, 96, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "fractional zero-width clip");
    zero_width.clip = {0, .25f, 32, 0};
    check(ui_gl_draw(&r, empty, 64, 64, {0, 0, 128, 128}, &e), e.message);
    check(read_rgba({32, 127, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "fractional zero-height clip");
    glEnable(static_cast<GLenum>(-1));
    check(!ui_gl_draw(&r, data, 64, 64, {0, 0, 128, 128}, &e) && glGetError() == GL_NO_ERROR,
          "pending GL error not attributed to UI draw");
    UiCommand invalid{white.id, {0, 0, 64, 64}, 1, 6};
    auto bad = data;
    bad.commands = &invalid;
    check(!ui_gl_draw(&r, bad, 64, 64, {0, 0, 128, 128}, &e), "reject invalid command span");
    check(ui_begin(c, {0, 0, 64, 64}, input) == UI_OK &&
              ui_box(c, {0, 0, 64, 64}, {1, 0, 0, 1}, {1, 1, 1, 1}, {2, 2, 2, 2}, {16, 16, 16, 16}) &&
              ui_end(c) == UI_OK && ui_draw_data(c, &data) == UI_OK,
          "rounded box");
    glClear(GL_COLOR_BUFFER_BIT);
    check(ui_gl_draw(&r, data, 64, 64, {0, 0, 128, 128}, &e), e.message);
    check(read_rgba({1, 126, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "rounded corner");
    check(read_rgba({64, 64, 1, 1}, px, 4, &e) && px[0] == 255 && px[2] == 0, "box center");
    check(read_rgba({64, 126, 1, 1}, px, 4, &e) && px[0] == 255 && px[1] == 255 && px[2] == 255,
          "box border");
    // Retained ECS drag preview is drawn after the target, uses actual
    // renderer texture/alpha and clipping, then disappears on the one drop.
    using namespace veingine::ecs;
    auto *world=ecs_create({8,ui_component_count(),8});
    auto *tree=ui_tree_create({8,4,0});UiComponents ids{};
    check(world&&tree&&ui_register_components(world,&ids)==ECS_OK,"drag ECS create");
    auto spawn=[&](float x,float y,float width,float height,EcsEntity *out){
        Node n{};n.position_type=PositionType::Absolute;n.left=veingine::ui::px(x);n.top=veingine::ui::px(y);
        n.width=veingine::ui::px(width);n.height=veingine::ui::px(height);
        return ui_node_spawn(world,ids,n,{},out)==ECS_OK;
    };
    EcsEntity source{},destination{};
    const DragSource drag{{1,{71,9},2},3,{white.id,{0,1,1,-1},{10,10},{1,0,0,.5f}},{2,2},true};
    const DropTarget drop{1,{2,{101,9},3},true};
    const BackgroundColor green{{0,1,0,1}};
    check(spawn(2,2,12,12,&source)&&spawn(30,10,20,20,&destination)&&
          ecs_add(world,source,ids.drag_source,&drag)==ECS_OK&&ecs_add(world,destination,ids.drop_target,&drop)==ECS_OK&&
          ecs_add(world,destination,ids.background,&green)==ECS_OK&&ui_tree_layout(tree,world,ids,{0,0,64,64})==TREE_OK,"drag source/target");
    UiTreeRoute route{};
    auto interact=[&](UiPoint point,bool held,bool press,bool release){
        return ui_tree_interact(tree,{point,0,held,press,release,0,nullptr,0},&route)==TREE_OK;
    };
    auto render_tree=[&](){
        glClearColor(0,0,1,1);glClear(GL_COLOR_BUFFER_BIT);
        return ui_begin(c,{0,0,64,64},{})==UI_OK&&ui_tree_draw(tree,c)==TREE_OK&&ui_end(c)==UI_OK&&
            ui_draw_data(c,&data)==UI_OK&&ui_gl_draw(&r,data,64,64,{0,0,128,128},&e);
    };
    check(interact({5,5},true,true,false)&&interact({32,16},true,false,false)&&route.drag_started.entity==source&&
          ui_tree_drag_view(tree).target.entity==destination&&render_tree(),"real drag preview");
    check(read_rgba({72,87,1,1},px,4,&e)&&px[0]>=126&&px[0]<=129&&px[1]>=126&&px[1]<=129&&px[2]==0,"preview alpha over target");
    check(read_rgba({62,87,1,1},px,4,&e)&&px[0]==0&&px[1]==255&&px[2]==0,"target outside preview");
    check(interact({32,16},false,false,true)&&route.drop.source.entity==source&&route.drop.target.entity==destination&&render_tree(),"one drop removes preview");
    check(read_rgba({72,87,1,1},px,4,&e)&&px[0]==0&&px[1]==255&&px[2]==0,"no ghost after release");
    ui_tree_destroy(tree);ecs_destroy(world);
    // Real clipped focus reveal then another draw of the same ECS tree.
    world=ecs_create({8,ui_component_count(),8});tree=ui_tree_create({8,4,0});
    check(world&&tree&&ui_register_components(world,&ids)==ECS_OK,"focus scroll ECS create");
    Node pane{};pane.position_type=PositionType::Absolute;pane.left=veingine::ui::px(8);pane.top=veingine::ui::px(8);
    pane.width=veingine::ui::px(48);pane.height=veingine::ui::px(30);pane.overflow_y=Overflow::Scroll;
    EcsEntity panel{},first{},second{};
    const ScrollPosition scroll{};const BackgroundColor dark{{.1f,.1f,.1f,1}},gold{{.8f,.55f,.1f,1}};
    check(ui_node_spawn(world,ids,pane,{},&panel)==ECS_OK&&ecs_add(world,panel,ids.scroll,&scroll)==ECS_OK&&
          ecs_add(world,panel,ids.background,&dark)==ECS_OK,"scroll owner");
    auto control=[&](float y,int32_t order,EcsEntity *out){
        Node n{};n.position_type=PositionType::Absolute;n.left=veingine::ui::px(2);n.top=veingine::ui::px(y);
        n.width=veingine::ui::px(44);n.height=veingine::ui::px(20);
        const FocusTarget focus{true,true,true};const Interaction state{};
        return ui_node_spawn(world,ids,n,{panel,order},out)==ECS_OK&&ecs_add(world,*out,ids.focus,&focus)==ECS_OK&&
               ecs_add(world,*out,ids.interaction,&state)==ECS_OK&&ecs_add(world,*out,ids.background,&green)==ECS_OK;
    };
    check(control(0,0,&first)&&control(60,1,&second)&&ui_tree_layout(tree,world,ids,{0,0,64,64})==TREE_OK,"ordinary scroll controls");
    auto key=[&](uint32_t keys){UiInput event{};event.mouse={63,63};event.keys_pressed=keys;return ui_tree_interact(tree,event,&route)==TREE_OK;};
    check(key(UI_TAB)&&route.focused==first&&render_tree(),"first visible focus rendered");
    check(read_rgba({40,104,1,1},px,4,&e)&&px[0]==0&&px[1]==255&&px[2]==0,"first row actual green pixels");
    check(read_rgba({40,60,1,1},px,4,&e)&&px[0]>=24&&px[0]<=27&&px[1]>=24&&px[1]<=27,"offscreen second row clipped");
    check(key(UI_TAB)&&route.layout_required&&route.focused==second&&ui_tree_layout(tree,world,ids,{0,0,64,64})==TREE_OK&&ui_tree_focused(tree)==second,"reveal actual focus");
    check(ecs_set(world,second,ids.background,&gold)==ECS_OK&&render_tree(),"caller focus style rendered");
    check(read_rgba({40,60,1,1},px,4,&e)&&px[0]>=202&&px[0]<=205&&px[1]>=138&&px[1]<=142&&px[2]>=24&&px[2]<=27,"revealed gold row pixels");
    check(read_rgba({40,104,1,1},px,4,&e)&&px[0]>=24&&px[0]<=27,"old row now clipped");
    check(read_rgba({40,40,1,1},px,4,&e)&&px[0]==0&&px[1]==0&&px[2]==255,"outside pane unchanged");
    if(const char *capture=getenv("VEINGINE_UI_FOCUS_CAPTURE")){
        uint8_t pixels[128*128*4]{};check(read_rgba({0,0,128,128},pixels,sizeof(pixels),&e),"focus capture");
        auto *file=fopen(capture,"wb");check(file&&fwrite(pixels,1,sizeof(pixels),file)==sizeof(pixels)&&fclose(file)==0,"write focus capture");
    }
    puts("UI GL scroll focus: actual before/after clipping and focused style PASS");
    ui_tree_destroy(tree);ecs_destroy(world);
    ui_destroy(c);
    ui_gl_destroy(&r);
    texture_destroy(&white);
    target_destroy(&target);
    window_close(&w);
    puts("UI GL pixels, clipping, alpha and state passed");
}
