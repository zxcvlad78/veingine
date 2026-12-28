#include "tree_internal.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
namespace veingine::ui::tree_detail {
namespace {
const TextFieldStyle *style(const UiTree *t,const Record &r){
    return static_cast<const TextFieldStyle *>(ecs::ecs_get_const(t->world,r.entity,t->ids.text_field_style));
}
const TextFont *font(const UiTree *t,const Record &r){
    return static_cast<const TextFont *>(ecs::ecs_get_const(t->world,r.entity,t->ids.text_font));
}
bool valid_style(const TextFieldStyle &s){
    return detail::color_valid(s.selection)&&detail::color_valid(s.caret)&&detail::color_valid(s.disabled_text)&&
           isfinite(s.caret_width)&&s.caret_width>0;
}
}
bool text_field_valid(const UiTree *t,const Record &r,float *out_scale,size_t *out_length){
    float scale{};size_t length{};const auto *skin=style(t,r);
    const bool valid=detail::text_buffer_length(r.text_field->bytes,r.text_field->capacity,&length)&&
        text_scale(font(t,r),&scale)&&(!skin||valid_style(*skin));
    if(valid&&out_scale)*out_scale=scale;
    if(valid&&out_length)*out_length=length;
    return valid;
}
bool text_field_input(UiTree *t,Record &r,const UiInput &input,bool already_focused,bool pointer,bool keyboard,UiClipboardResult *clipboard,UiHistoryResult *history){
    float scale{};size_t length{};if(r.disabled||!text_field_valid(t,r,&scale,&length))return false;
    auto &field=*r.text_field;const auto *skin=style(t,r);
    // Raw keyboard/text is granted at most once by UiTree. Pointer Shift
    // remains meaningful for selection even when Tab consumes keyboard.
    UiInput in=input;
    if(!keyboard||(input.left_pressed&&!pointer&&(in.keys_pressed&(UI_COPY|UI_CUT|UI_PASTE|UI_UNDO|UI_REDO)))){
        in.keys_pressed&=UI_SHIFT;in.text=nullptr;in.text_bytes=0;
    }
    UiEditResult result{};
    if(!detail::text_edit(field.edit,r.computed.content,*font(t,r)->font,scale,skin?skin->caret_width:1,
        field.bytes,field.capacity,in,true,already_focused,pointer&&r.interaction->pressed,
        pointer&&(r.interaction->held||r.interaction->released),&length,&result,field.history))return false;
    field.changed=result.changed;field.submitted=result.submitted;
    if(clipboard)*clipboard=result.clipboard;
    if(history)*history=result.history;
    return true;
}
bool text_field_draw(const UiTree *t,const Record &r,UiContext *ctx){
    float scale{};size_t length{};if(!text_field_valid(t,r,&scale,&length))return false;
    const auto &field=*r.text_field;
    const auto *skin=style(t,r);
    const auto &palette=ctx->config.style;
    const auto *color=static_cast<const TextColor *>(ecs::ecs_get_const(t->world,r.entity,t->ids.text_color));
    const TextFieldStyle fallback{palette.accent,palette.text,palette.normal,1};
    const auto &v=skin?*skin:fallback;
    const bool focused=!r.disabled&&same(t->focused,r.entity);
    return detail::text_edit_draw(ctx,field.edit,r.computed.content,*font(t,r)->font,scale,v.caret_width,
            field.bytes,length,focused,r.disabled?v.disabled_text:color?color->color:palette.text,v.selection,v.caret,&t->preedit);
}
bool text_field_area(const UiTree *t,const Record &r,UiTextInputArea *out){
    float scale{};size_t length{};
    if(r.disabled||!text_field_valid(t,r,&scale,&length))return false;
    const auto *skin=style(t,r);const auto &field=*r.text_field;
    return detail::text_input_area(field.edit,r.computed.content,r.computed.clip,*font(t,r)->font,scale,
        skin?skin->caret_width:1,field.bytes,length,&t->preedit,out);
}
} // namespace veingine::ui::tree_detail

namespace veingine::ui {
bool ui_tree_text_input_area(const UiTree *t,UiTextInputArea *out){
    if(!out||!ui_tree_focused(t).generation)return false;
    const auto &r=t->records[tree_detail::focused_index(t)];
    return r.text_field&&tree_detail::text_field_area(t,r,out);
}
}
