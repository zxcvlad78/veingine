#include "internal.hpp"
#include "veingine/ui/font.hpp"
#include <math.h>
#include <float.h>
#include <string.h>

namespace veingine::ui {
namespace detail {
static bool equal(UiRect a, UiRect b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}
bool append(UiContext *c, const UiVertex *vertices, uint32_t count, UiTexture tex) {
    if (!active_frame(c))
        return false;
    if (!count)
        return true;
    UiRect clip = c->clips[c->clip_count - 1];
    if (clip.width <= 0 || clip.height <= 0)
        return true;
    bool merge = c->command_count && c->commands[c->command_count - 1].texture == tex &&
                 equal(c->commands[c->command_count - 1].clip, clip);
    if (count > c->config.max_vertices - c->vertex_count ||
        (!merge && c->command_count == c->config.max_commands))
        return fail(c, UI_LIMIT);
    if (!merge)
        c->commands[c->command_count++] = {tex, clip, c->vertex_count, 0};
    memcpy(c->vertices + c->vertex_count, vertices, size_t(count) * sizeof(UiVertex));
    c->vertex_count += count;
    c->commands[c->command_count - 1].count += count;
    return true;
}
// UV extents may be negative for flipped render-target images.
bool uv_valid(UiRect uv){
    return isfinite(uv.x)&&isfinite(uv.y)&&isfinite(uv.width)&&isfinite(uv.height)&&
           isfinite(uv.x+uv.width)&&isfinite(uv.y+uv.height);
}
bool quad(UiContext *c, UiRect r, UiRect uv, UiTexture tex, UiColor color) {
    if (!active_frame(c))
        return false;
    if (!rect_valid(r) || !uv_valid(uv) || !tex || !color_valid(color))
        return fail(c, UI_INVALID);
    UiRect clip = c->clips[c->clip_count - 1], vis = intersection(r, clip);
    if (vis.width <= 0 || vis.height <= 0 || color.a == 0)
        return true;
    const float x = r.x, y = r.y, X = x + r.width, Y = y + r.height, u = uv.x, v = uv.y, U = u + uv.width,
                V = v + uv.height;
    UiVertex vertices[] = {{{x, y}, {u, v}, {color.r, color.g, color.b, color.a}},
                           {{X, y}, {U, v}, {color.r, color.g, color.b, color.a}},
                           {{X, Y}, {U, V}, {color.r, color.g, color.b, color.a}},
                           {{x, y}, {u, v}, {color.r, color.g, color.b, color.a}},
                           {{X, Y}, {U, V}, {color.r, color.g, color.b, color.a}},
                           {{x, Y}, {u, V}, {color.r, color.g, color.b, color.a}}};
    return append(c, vertices, 6, tex);
}
} // namespace detail
UiStatus ui_draw_data(const UiContext *c, UiDrawData *out) {
    if (!out)
        return UI_INVALID;
    *out = {};
    if (!c)
        return UI_INVALID;
    if (c->in_frame || !c->published)
        return c->status == UI_OK ? UI_FRAME_STATE : c->status;
    *out = {c->vertices, c->commands, c->vertex_count, c->command_count};
    return UI_OK;
}
bool ui_push_clip(UiContext *c, UiRect r) {
    if (!detail::active_frame(c))
        return false;
    if (!detail::rect_valid(r))
        return detail::fail(c, UI_INVALID);
    if (c->clip_count == c->config.max_depth)
        return detail::fail(c, UI_LIMIT);
    c->clips[c->clip_count] = detail::intersection(c->clips[c->clip_count - 1], r);
    ++c->clip_count;
    return true;
}
bool ui_pop_clip(UiContext *c) {
    if (!c || !c->in_frame)
        return false;
    if (c->clip_count <= 1)
        return detail::fail(c, UI_FRAME_STATE);
    --c->clip_count;
    return c->status == UI_OK;
}
bool ui_fill(UiContext *c, UiRect r, UiColor color) {
    return c && detail::quad(c, r, {c->config.white_uv.x, c->config.white_uv.y, 0, 0},
                             c->config.white_texture, color);
}
bool ui_quad(UiContext *c,const UiPoint points[4],UiColor color){
    if(!detail::active_frame(c))return false;
    if(!points||!detail::color_valid(color))return detail::fail(c,UI_INVALID);
    float x0=points[0].x,x1=x0,y0=points[0].y,y1=y0;
    for(unsigned i=0;i<4;++i){
        const auto p=points[i];
        if(!isfinite(p.x)||!isfinite(p.y))return detail::fail(c,UI_INVALID);
        x0=fminf(x0,p.x);x1=fmaxf(x1,p.x);y0=fminf(y0,p.y);y1=fmaxf(y1,p.y);
    }
    const UiRect rect{x0,y0,x1-x0,y1-y0};
    if(!detail::rect_valid(rect))return detail::fail(c,UI_INVALID);
    const auto visible=detail::intersection(rect,c->clips[c->clip_count-1]);
    if(color.a==0||visible.width<=0||visible.height<=0)return true;
    const unsigned indices[]{0,1,2,0,2,3};
    UiVertex vertices[6]{};
    for(unsigned i=0;i<6;++i){
        const auto p=points[indices[i]];
        vertices[i]={{p.x,p.y},{c->config.white_uv.x,c->config.white_uv.y},{color.r,color.g,color.b,color.a}};
    }
    return detail::append(c,vertices,6,c->config.white_texture);
}
bool ui_line(UiContext *c,UiPoint a,UiPoint b,float width,UiColor color){
    if(!detail::active_frame(c))return false;
    if(!isfinite(a.x)||!isfinite(a.y)||!isfinite(b.x)||!isfinite(b.y)||!isfinite(width)||width<0||
       !detail::color_valid(color))return detail::fail(c,UI_INVALID);
    if(!width||color.a==0)return true;
    const double dx=double(b.x)-a.x,dy=double(b.y)-a.y,d=hypot(dx,dy),h=width*.5;
    if(d==0)return ui_fill(c,{float(a.x-h),float(a.y-h),width,width},color);
    const float ux=float(dx/d*h),uy=float(dy/d*h);
    const UiPoint points[]{{a.x-ux-uy,a.y-uy+ux},{b.x+ux-uy,b.y+uy+ux},
                           {b.x+ux+uy,b.y+uy-ux},{a.x-ux+uy,a.y-uy-ux}};
    return ui_quad(c,points,color);
}
bool ui_image(UiContext *c, UiRect r, UiRect uv, UiTexture texture, UiColor color) {
    return detail::quad(c, r, uv, texture, color);
}
bool ui_border(UiContext *c, UiRect r, float thickness, UiColor color) {
    if (!detail::active_frame(c))
        return false;
    if (!detail::rect_valid(r) || !isfinite(thickness) || thickness < 0 || !detail::color_valid(color))
        return detail::fail(c, UI_INVALID);
    float t = fminf(thickness, fminf(r.width, r.height) * .5f);
    if (t <= 0)
        return true;
    return ui_fill(c, {r.x, r.y, r.width, t}, color) &&
           ui_fill(c, {r.x, r.y + r.height - t, r.width, t}, color) &&
           ui_fill(c, {r.x, r.y + t, t, r.height - 2 * t}, color) &&
           ui_fill(c, {r.x + r.width - t, r.y + t, t, r.height - 2 * t}, color);
}
bool ui_text_scaled(UiContext *c, const UiFont &font, UiPoint pos, const char *text, size_t bytes,
                    UiColor color, float scale) {
    if (!detail::active_frame(c))
        return false;
    if ((bytes && !text) || !font.texture || !detail::font_metrics_valid(font) || !isfinite(scale) ||
        scale <= 0 || !isfinite(pos.x) || !isfinite(pos.y) || !detail::color_valid(color))
        return detail::fail(c, UI_INVALID);
    const float line = font.line_height * scale;
    float x = pos.x, y = pos.y + font.ascent * scale;
    const UiGlyph *previous=nullptr;
    if (!isfinite(line) || !isfinite(y))
        return detail::fail(c, UI_INVALID);
    for (size_t offset = 0; offset < bytes;) {
        uint32_t cp = ui_utf8_next(text, bytes, &offset);
        if (cp == '\n') {
            x = pos.x;
            previous=nullptr;
            y += line;
            if (!isfinite(y))
                return detail::fail(c, UI_INVALID);
            continue;
        }
        if (cp == '\r')
            continue;
        detail::GlyphPlacement placement{};
        if(!detail::glyph_placement(font,cp,&previous,&placement))
            return detail::fail(c,UI_INVALID);
        const auto *g=placement.glyph;
        if(!g)continue;
        if (g->width > 0 && g->height > 0 &&
            !detail::quad(
                c, {x + (placement.adjustment+g->bearing_x) * scale, y - g->bearing_y * scale, g->width * scale, g->height * scale},
                g->uv, font.texture, color))
            return false;
        x += placement.advance * scale;
        if (!isfinite(x) || !isfinite(y))
            return detail::fail(c, UI_INVALID);
    }
    return true;
}
bool ui_text_fitted(UiContext *c,const UiFont &font,UiPoint pos,const char *text,size_t bytes,UiColor color,float scale,const UiTextFit &fit){
    if(!detail::active_frame(c))return false;
    if(fit.prefix_bytes>bytes||!isfinite(fit.prefix_width)||fit.prefix_width<0||!isfinite(fit.width)||fit.width<fit.prefix_width)
        return detail::fail(c,UI_INVALID);
    return ui_text_scaled(c,font,pos,text,fit.prefix_bytes,color,scale)&&
        (!fit.ellipsis||ui_text_scaled(c,font,{pos.x+fit.prefix_width*scale,pos.y},ui_ellipsis,sizeof(ui_ellipsis)-1,color,scale));
}
bool detail::draw_wrapped_lines(UiContext *ctx,const UiFont &font,UiRect box,const char *text,size_t bytes,
                                UiColor color,float scale,const WrapBudget &budget,TextAlign align){
    if(!active_frame(ctx)||!rect_valid(box)||!color_valid(color)||!font.texture||
       !isfinite(scale)||scale<=0||align>TextAlign::Right||!isfinite(budget.line_height)||budget.line_height<=0)return false;
    if(!budget.lines)return true;
    struct Draw {UiContext *ctx;const UiFont *font;const char *bytes;UiRect box;UiColor color;float scale,line_height;TextAlign align;};
    Draw state{ctx,&font,text,box,color,scale,budget.line_height,align};
    auto sink=[](void *opaque,size_t offset,const UiWrappedLine &line,size_t index){
        const auto &s=*static_cast<const Draw *>(opaque);
        if(!line.bytes)return true;
        const double spare=fmax(0.,double(s.box.width)-double(line.width)*s.scale);
        const double x=double(s.box.x)+(s.align==TextAlign::Center?spare*.5:s.align==TextAlign::Right?spare:0);
        const double y=double(s.box.y)+double(index)*s.line_height;
        if(fabs(x)>FLT_MAX||fabs(y)>FLT_MAX)return false;
        return ui_text_scaled(s.ctx,*s.font,{float(x),float(y)},s.bytes+offset,line.bytes,s.color,s.scale);
    };
    return wrapped_lines(font,text,bytes,budget.width,budget.lines,nullptr,sink,&state);
}
bool ui_text(UiContext *c, const UiFont &font, UiPoint pos, const char *text, size_t bytes, UiColor color) {
    return ui_text_scaled(c, font, pos, text, bytes, color, 1);
}
} // namespace veingine::ui
