#pragma once
#include "veingine/ui/context.hpp"
#include "veingine/ui/components.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/ui/font.hpp"
#include "veingine/ui/layout.hpp"
#include "veingine/ui/text_edit.hpp"
#include "text_preedit.hpp"
#include <math.h>

namespace veingine::ui {
struct Layout {
    UiRect bounds;
    UiAxis axis;
    float cursor, spacing;
};
struct UiContext {
    UiConfig config;
    UiVertex *vertices;
    UiCommand *commands;
    UiRect *clips;
    Layout *layouts;
    UiInput input;
    uint32_t vertex_count, command_count, clip_count, layout_count;
    UiStatus status;
    UiId hot, active, focus;
    UiTextEditState edit;
    detail::Preedit preedit;
    UiTextInputArea text_area{};
    bool text_area_valid{};
    bool in_frame, published, focus_touched, focus_seen, wheel_used;
    size_t allocated_bytes;
};
namespace detail {
bool active_frame(UiContext *);
bool fail(UiContext *, UiStatus);
bool rect_valid(UiRect);
bool uv_valid(UiRect);
bool color_valid(UiColor);
bool font_metrics_valid(const UiFont &);
inline bool glyph_metrics_valid(const UiGlyph &g) {
    return isfinite(g.width) && g.width >= 0 && isfinite(g.height) && g.height >= 0 &&
           isfinite(g.bearing_x) && isfinite(g.bearing_y) && isfinite(g.advance) && g.advance >= 0 &&
           isfinite(g.uv.x) && isfinite(g.uv.y) && isfinite(g.uv.width) && isfinite(g.uv.height) &&
           isfinite(g.uv.x + g.uv.width) && isfinite(g.uv.y + g.uv.height);
}
struct GlyphPlacement {
    const UiGlyph *glyph{};
    float adjustment{}, advance{};
};
template<bool Kerned>
inline bool glyph_placement(const UiFont &font,uint32_t cp,const UiGlyph **previous,GlyphPlacement *out){
    const auto *glyph=ui_font_glyph(font,cp);
    if(!glyph){*out={};return true;}
    if(!glyph_metrics_valid(*glyph))return false;
    if constexpr(Kerned){
        const float adjustment=*previous?ui_font_kerning(font,(*previous)->codepoint,glyph->codepoint):0;
        const float advance=glyph->advance+adjustment;
        if(!isfinite(advance)||advance<0)return false;
        *out={glyph,adjustment,advance};*previous=glyph;
    }else{
        *out={glyph,0,glyph->advance};
    }
    return true;
}
inline bool glyph_placement(const UiFont &font,uint32_t cp,const UiGlyph **previous,GlyphPlacement *out){
    return font.kerning_count?glyph_placement<true>(font,cp,previous,out):glyph_placement<false>(font,cp,previous,out);
}
UiRect intersection(UiRect, UiRect);
bool contains(UiRect, UiPoint);
bool hover(UiContext *, UiRect);
bool interact(UiContext *, UiId, UiRect);
bool choice_toggle(bool &value,bool activated);
bool choice_mark(UiContext *,UiRect,bool checked,bool radio,UiColor fill,UiColor border,UiColor mark,float border_width);
UiColor control_color(const UiContext *, UiId);
bool quad(UiContext *, UiRect, UiRect uv, UiTexture, UiColor);
bool append(UiContext *, const UiVertex *, uint32_t count, UiTexture);
// The sole UTF-8 reducer and glyph/selection painter; neither owns event routing.
// text_edit length must be initialized via text_buffer_length before routing.
// Shared bounded word-wrapped line traversal for measure and draw. Width is
// in native font units. The caller derives the line budget from its box.
struct WrappedMetrics {float width{};size_t lines{},first_bytes{};}; // reuse measured first line in single-line tooltips
using WrappedLineSink=bool (*)(void *,size_t offset,const UiWrappedLine &,size_t line_index);
struct WrapBudget {float width{},line_height{};size_t lines{};}; // width native font units, height logical pixels
bool wrap_budget(const UiFont &,float scale,float available_width,float available_height,WrapBudget *);
bool wrapped_lines(const UiFont &,const char *,size_t,float width,size_t max_lines,
                   WrappedMetrics *,WrappedLineSink=nullptr,void *user=nullptr);
bool draw_wrapped_lines(UiContext *,const UiFont &,UiRect,const char *,size_t,UiColor,float scale,
                        const WrapBudget &,TextAlign align=TextAlign::Left);
bool text_buffer_length(const char *,size_t,size_t *);
bool text_edit(UiTextEditState &,UiRect,const UiFont &,float scale,float caret_width,
               char *,size_t,const UiInput &,bool focused,bool already_focused,bool pressed,bool dragging,
               size_t *length,UiEditResult *,UiTextHistory *history=nullptr);
bool text_input_area(const UiTextEditState &,UiRect inner,UiRect clip,const UiFont &,float scale,float caret_width,
                     const char *,size_t,const Preedit *,UiTextInputArea *);
bool text_edit_draw(UiContext *,const UiTextEditState &,UiRect,const UiFont &,float scale,float caret_width,
                    const char *,size_t,bool focused,UiColor text,UiColor selection,UiColor caret,const Preedit *preedit=nullptr,UiTextInputArea *area=nullptr);
} // namespace detail
} // namespace veingine::ui
