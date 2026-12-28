#include "internal.hpp"
#include "text_history.hpp"
#include <math.h>
#include <string.h>
namespace veingine::ui {
namespace {
static size_t previous(const char *text, size_t offset) {
    if (offset)
        do {
            --offset;
        } while (offset && (static_cast<uint8_t>(text[offset]) & 0xc0) == 0x80);
    return offset;
}
static size_t next(const char *text, size_t bytes, size_t offset) {
    if (offset < bytes)
        ui_utf8_next(text, bytes, &offset);
    return offset;
}
static size_t boundary(const char *text, size_t bytes, size_t offset) {
    if (offset > bytes)
        offset = bytes;
    while (offset < bytes && offset && (static_cast<uint8_t>(text[offset]) & 0xc0) == 0x80)
        --offset;
    return offset;
}
// Single-line token navigation. Unicode White_Space is the delimiter;
// ASCII punctuation is its own run, with underscore joining identifiers.
// Other non-ASCII scalars stay together (not a UAX #29 segmenter).
enum class Token : uint8_t { whitespace, word, punctuation };
static Token token_next(const char *text, size_t bytes, size_t *offset) {
    const uint32_t cp=ui_utf8_next(text,bytes,offset);
    if((cp>=0x9&&cp<=0xd)||cp==0x20||cp==0x85||cp==0xa0||cp==0x1680||
       (cp>=0x2000&&cp<=0x200a)||cp==0x2028||cp==0x2029||cp==0x202f||cp==0x205f||cp==0x3000)
        return Token::whitespace;
    if(cp>=0x80||(cp>='a'&&cp<='z')||(cp>='A'&&cp<='Z')||(cp>='0'&&cp<='9')||cp=='_')
        return Token::word;
    return Token::punctuation;
}
static size_t previous_word(const char *text,size_t bytes,size_t offset) {
    Token kind=Token::whitespace;
    while(offset){
        const size_t start=previous(text,offset);
        size_t end=start;
        const Token current=token_next(text,bytes,&end);
        if(kind!=Token::whitespace&&current!=kind)break;
        kind=current;
        offset=start;
    }
    return offset;
}
static size_t next_word(const char *text,size_t bytes,size_t offset) {
    if(offset==bytes)return offset;
    Token kind=token_next(text,bytes,&offset);
    while(offset<bytes){
        size_t end=offset;
        const Token current=token_next(text,bytes,&end);
        if(current!=kind&&current!=Token::whitespace)break;
        kind=current;
        offset=end;
    }
    return offset;
}
static bool insertable(uint32_t cp, size_t bytes) {
    return cp >= 32 && cp != 127 && (cp != 0xfffd || bytes == 3);
}
static bool valid_text(const char *text, size_t bytes) {
    for (size_t i = 0; i < bytes;) {
        size_t start = i;
        auto cp = ui_utf8_next(text, bytes, &i);
        if (!insertable(cp, i - start))
            return false;
    }
    return true;
}
static size_t mouse_cursor(const UiFont &font, const char *buffer, size_t length, float x) {
    float pen = 0;
    const UiGlyph *previous=nullptr;
    for (size_t offset = 0; offset < length;) {
        size_t start = offset;
        auto cp = ui_utf8_next(buffer, length, &offset);
        detail::GlyphPlacement placement{};
        if(!detail::glyph_placement(font,cp,&previous,&placement))return start;
        const float advance=placement.advance;
        if (x < pen + advance * .5f)
            return start;
        pen += advance;
    }
    return length;
}
static bool erase_selection(UiTextEditState &state,char *buffer,size_t cap,size_t &length,
                            detail::HistoryBatch &batch,const UiTextEditState &before,UiHistoryResult &history_result) {
    const size_t from=state.cursor<state.anchor?state.cursor:state.anchor,
                 to=state.cursor>state.anchor?state.cursor:state.anchor;
    if(from==to)return false;
    const auto recorded=batch.history?detail::history_begin(batch,buffer,cap,length,from,to-from,0,before):UiHistoryResult::None;
    memmove(buffer+from,buffer+to,length-to+1);
    length-=to-from;state.cursor=state.anchor=from;
    if(recorded==UiHistoryResult::Recorded)detail::history_end(batch,recorded,buffer,state);
    if(recorded!=UiHistoryResult::None)history_result=recorded;
    return true;
}
bool insert_text(UiTextEditState &state,char *buffer,size_t cap,size_t &length,const char *text,size_t bytes,
                 detail::HistoryBatch &batch,UiHistoryResult &history_result) {
    // Count the accepted UTF-8 prefix, then move the trailing text once.
    const size_t first=state.anchor<state.cursor?state.anchor:state.cursor;
    const size_t last=state.anchor>state.cursor?state.anchor:state.cursor;
    const size_t selected=last-first,room=cap-1-(length-selected);
    size_t accepted=0,consumed=0;
    for(size_t i=0;i<bytes;){
        const size_t start=i;const uint32_t cp=ui_utf8_next(text,bytes,&i);
        const size_t n=i-start;
        if(insertable(cp,n)){
            if(n>room-accepted)break;
            accepted+=n;
        }
        consumed=i;
    }
    if(!accepted)return false;
    // A replacement with identical filtered bytes only changes selection
    // geometry. Preserve redo and avoid a spurious text-history record.
    bool identical=batch.history&&selected==accepted;
    if(identical){
        size_t matched=0;
        for(size_t i=0;i<consumed;){
            const size_t start=i;const uint32_t cp=ui_utf8_next(text,consumed,&i);
            const size_t n=i-start;
            if(insertable(cp,n)){
                if(memcmp(buffer+first+matched,text+start,n)){identical=false;break;}
                matched+=n;
            }
        }
    }
    const auto recorded=batch.history&&!identical?detail::history_begin(batch,buffer,cap,length,first,selected,accepted,state):UiHistoryResult::None;
    memmove(buffer+first+accepted,buffer+last,length-last+1);
    size_t written=0;
    for(size_t i=0;i<consumed;){
        const size_t start=i;const uint32_t cp=ui_utf8_next(text,consumed,&i);
        const size_t n=i-start;
        if(insertable(cp,n)){
            memcpy(buffer+first+written,text+start,n);written+=n;
        }
    }
    state.cursor=state.anchor=first+accepted;
    length=length-selected+accepted;
    if(recorded==UiHistoryResult::Recorded)detail::history_end(batch,recorded,buffer,state);
    if(recorded!=UiHistoryResult::None)history_result=recorded;
    return true;
}
UiClipboardResult clipboard_edit(UiTextEditState &state,char *buffer,size_t cap,size_t &length,const UiInput &in,bool &changed,detail::HistoryBatch &batch,UiHistoryResult &history_result) {
    const uint32_t action=in.keys_pressed&(UI_COPY|UI_CUT|UI_PASTE);
    if(action!=UI_COPY&&action!=UI_CUT&&action!=UI_PASTE)return UiClipboardResult::Failed;
    const auto *clip=in.clipboard;
    if(action==UI_PASTE){
        if(!clip||!clip->read||!clip->release)return UiClipboardResult::Unavailable;
        const size_t selected=state.anchor>state.cursor?state.anchor-state.cursor:state.cursor-state.anchor;
        if(length-selected==cap-1)return UiClipboardResult::Empty;
        UiClipboardText value{};
        const size_t limit=cap-1;
        try {
            if(!clip->read(clip->user,limit,&value))return UiClipboardResult::Failed;
        }catch(...){return UiClipboardResult::Failed;}
        const auto src=reinterpret_cast<uintptr_t>(value.bytes),dst=reinterpret_cast<uintptr_t>(buffer);
        const bool overlaps=value.length&&(src>=dst?src-dst<cap:dst-src<value.length);
        const bool valid=value.length<=limit&&(!value.length||value.bytes)&&!overlaps;
        if(valid&&value.length)changed=insert_text(state,buffer,cap,length,value.bytes,value.length,batch,history_result);
        clip->release(clip->user,value);
        return !valid?UiClipboardResult::Failed:changed?UiClipboardResult::Pasted:UiClipboardResult::Empty;
    }
    const size_t first=state.cursor<state.anchor?state.cursor:state.anchor;
    const size_t last=state.cursor>state.anchor?state.cursor:state.anchor;
    if(first==last)return UiClipboardResult::Empty;
    if(!clip||!clip->write)return UiClipboardResult::Unavailable;
    try {
        if(!clip->write(clip->user,buffer+first,last-first))return UiClipboardResult::Failed;
    }catch(...){return UiClipboardResult::Failed;}
    if(action==UI_CUT){const auto before=state;changed=erase_selection(state,buffer,cap,length,batch,before,history_result);return UiClipboardResult::Cut;}
    return UiClipboardResult::Copied;
}
float position(const UiFont &font,const char *buffer,size_t length,float scale){
    return ui_measure_text(font,buffer,length).x*scale;
}
bool reveal(UiTextEditState &state,UiRect inner,const UiFont &font,const char *buffer,size_t length,float scale,float width){
    state.cursor=boundary(buffer,length,state.cursor);state.anchor=boundary(buffer,length,state.anchor);
    const float caret=position(font,buffer,state.cursor,scale),full=position(font,buffer,length,scale);
    if(!isfinite(caret)||!isfinite(full)||!isfinite(full+width))return false;
    const float max_scroll=fmaxf(0,full-inner.width+width);
    state.scroll=fminf(max_scroll,fmaxf(0,isfinite(state.scroll)?state.scroll:0));
    if(caret<state.scroll)state.scroll=caret;
    if(caret+width>state.scroll+inner.width)state.scroll=fmaxf(0,caret+width-inner.width);
    return true;
}
}
bool detail::text_buffer_length(const char *buffer,size_t cap,size_t *length){
    if(!buffer||!cap||!length)return false;
    const auto *end=static_cast<const char *>(memchr(buffer,0,cap));
    if(!end)return false;
    *length=size_t(end-buffer);return valid_text(buffer,*length);
}
bool detail::text_edit(UiTextEditState &state,UiRect inner,const UiFont &font,float scale,float width,
                       char *buffer,size_t cap,const UiInput &in,bool focused,bool already_focused,bool pressed,bool dragging,
                       size_t *out_length,UiEditResult *result,UiTextHistory *history){
    if(!out_length||!result||!rect_valid(inner)||!font_metrics_valid(font)||!isfinite(scale)||scale<=0||
       !isfinite(width)||width<=0||(in.text_bytes&&!in.text)||!isfinite(in.mouse.x)||!isfinite(in.mouse.y))return false;
    *result={};size_t length=*out_length;
    if(!buffer||!cap||length>=cap||buffer[length])return false;
    const uint32_t keys=in.keys_pressed;
    const bool word=(keys&UI_WORD)!=0;
    if(focused&&pressed){
        if(!already_focused)state.scroll=0;
        if(!isfinite(state.scroll))state.scroll=0;
        state.cursor=mouse_cursor(font,buffer,length,float((double(in.mouse.x)-inner.x+state.scroll)/scale));
        if(!already_focused||!(keys&UI_SHIFT))state.anchor=state.cursor;
    }
    if(focused){
        state.cursor=boundary(buffer,length,state.cursor);state.anchor=boundary(buffer,length,state.anchor);
        if(!pressed&&dragging)
            state.cursor=mouse_cursor(font,buffer,length,float((double(in.mouse.x)-inner.x+state.scroll)/scale));
        if(keys&(UI_UNDO|UI_REDO)){
            // History commands cannot also edit raw text, touch clipboard,
            // move the caret with another key, or submit the field.
            const uint32_t action=keys&(UI_UNDO|UI_REDO);
            if((action!=UI_UNDO&&action!=UI_REDO)||(keys&(UI_COPY|UI_CUT|UI_PASTE)))
                result->history=UiHistoryResult::Invalid;
            else{
                result->history=detail::history_replay(history,buffer,cap,length,state,action==UI_REDO);
                result->changed=result->history==UiHistoryResult::Undone||result->history==UiHistoryResult::Redone;
            }
            result->focused=true;
            if(!reveal(state,inner,font,buffer,length,scale,width))return false;
            *out_length=length;return true;
        }
        if (keys & UI_SELECT_ALL) {
            state.anchor = 0;
            state.cursor = length;
        } else if (keys & (UI_HOME | UI_END | UI_LEFT | UI_RIGHT)) {
            if (keys & UI_HOME)
                state.cursor = 0;
            else if (keys & UI_END)
                state.cursor = length;
            else if (keys & UI_LEFT)
                state.cursor = !(keys & UI_SHIFT) && state.anchor != state.cursor
                                ? (state.anchor < state.cursor ? state.anchor : state.cursor)
                                : word?previous_word(buffer,length,state.cursor):previous(buffer,state.cursor);
            else if (keys & UI_RIGHT)
                state.cursor = !(keys & UI_SHIFT) && state.anchor != state.cursor
                                ? (state.anchor > state.cursor ? state.anchor : state.cursor)
                                : word?next_word(buffer,length,state.cursor):next(buffer,length,state.cursor);
            if (!(keys & UI_SHIFT))
                state.anchor = state.cursor;
        }
        detail::HistoryBatch batch{history};
        if(keys&(UI_COPY|UI_CUT|UI_PASTE)){
            // One explicit clipboard action. Never also submit a console or
            // insert another event's text in the same snapshot.
            result->clipboard=clipboard_edit(state,buffer,cap,length,in,result->changed,batch,result->history);
            result->focused=true;
        }else{
            if (keys & UI_BACKSPACE) {
                const auto before=state;
                if (state.anchor == state.cursor)
                    state.anchor = word?previous_word(buffer,length,state.cursor):previous(buffer,state.cursor);
                result->changed |= erase_selection(state,buffer,cap,length,batch,before,result->history);
            }
            if (keys & UI_DELETE) {
                const auto before=state;
                if (state.anchor == state.cursor)
                    state.anchor = word?next_word(buffer,length,state.cursor):next(buffer,length,state.cursor);
                result->changed |= erase_selection(state,buffer,cap,length,batch,before,result->history);
            }
            result->changed |= insert_text(state,buffer,cap,length,in.text,in.text_bytes,batch,result->history);
            result->submitted=(keys&UI_ENTER)!=0;result->focused=true;
        }
        if(batch.admitted)detail::history_finish(batch,buffer,length);
        if(!reveal(state,inner,font,buffer,length,scale,width))return false;
    }
    *out_length=length;return true;
}
// Composition is a transient display of the selected range's replacement.
// Three runs use the same font metrics and drawing; boundaries intentionally
// separate kerning until the committed line is rendered normally.
struct PreeditGeometry {size_t first,last;float prefix,composition,cursor,selected,scroll,height;};
static bool preedit_geometry(UiTextEditState edit,UiRect inner,const UiFont &font,float scale,float width,
                             const char *buffer,size_t length,const detail::Preedit &p,PreeditGeometry &g){
    edit.cursor=boundary(buffer,length,edit.cursor);edit.anchor=boundary(buffer,length,edit.anchor);
    const size_t first=edit.cursor<edit.anchor?edit.cursor:edit.anchor,last=edit.cursor>edit.anchor?edit.cursor:edit.anchor;
    const float prefix=position(font,buffer,first,scale);
    const float composition=position(font,p.storage,p.length,scale);
    const float suffix=position(font,buffer+last,length-last,scale);
    const float cursor=prefix+position(font,p.storage,p.caret,scale);
    const float selected=prefix+position(font,p.storage,p.selection_end,scale);
    const float full=prefix+composition+suffix,height=font.line_height*scale;
    if(!isfinite(prefix)||!isfinite(composition)||!isfinite(suffix)||!isfinite(cursor)||
       !isfinite(selected)||!isfinite(full+width)||!isfinite(height))return false;
    const float max_scroll=fmaxf(0,full-inner.width+width);
    float scroll=fminf(max_scroll,fmaxf(0,isfinite(edit.scroll)?edit.scroll:0));
    if(cursor<scroll)scroll=cursor;
    if(cursor+width>scroll+inner.width)scroll=fmaxf(0,cursor+width-inner.width);
    g={first,last,prefix,composition,cursor,selected,scroll,height};
    return true;
}
static bool publish_area(UiRect inner,UiRect clip,float cursor,UiTextInputArea *out){
    if(!out)return true;
    const auto visible=detail::intersection(inner,clip);
    if(visible.width<=0||visible.height<=0||!isfinite(cursor))return false;
    *out={visible,fmaxf(0,fminf(visible.width,inner.x+cursor-visible.x))};
    return true;
}
bool detail::text_input_area(const UiTextEditState &edit,UiRect inner,UiRect clip,const UiFont &font,float scale,float width,
                             const char *buffer,size_t length,const Preedit *p,UiTextInputArea *out){
    if(!out||!rect_valid(inner)||!rect_valid(clip)||!font_metrics_valid(font)||!isfinite(scale)||scale<=0||
       !isfinite(width)||width<=0)return false;
    if(p&&p->length){PreeditGeometry g{};return preedit_geometry(edit,inner,font,scale,width,buffer,length,*p,g)&&
        publish_area(inner,clip,g.cursor-g.scroll,out);}
    UiTextEditState state=edit;
    return reveal(state,inner,font,buffer,length,scale,width)&&
        publish_area(inner,clip,position(font,buffer,state.cursor,scale)-state.scroll,out);
}
static bool draw_preedit(UiContext *c,UiTextEditState edit,UiRect inner,const UiFont &font,float scale,float width,
                         const char *buffer,size_t length,UiColor text,UiColor selection,UiColor caret_color,
                         const detail::Preedit &p,UiTextInputArea *area){
    PreeditGeometry g{};
    if(!preedit_geometry(edit,inner,font,scale,width,buffer,length,p,g))return false;
    const auto [first,last,prefix,composition,cursor,selected,scroll,height]=g;
    if(area)publish_area(inner,c->clips[c->clip_count-1],cursor-scroll,area);
    const UiPoint pos{inner.x-scroll,inner.y+fmaxf(0,(inner.height-height)*.5f)};
    const float visible_height=fminf(height,inner.height);
    if(!ui_push_clip(c,inner))return false;
    bool ok=true;
    if(p.selection_end!=p.caret)
        ok=ui_fill(c,{pos.x+fminf(cursor,selected),pos.y,fabsf(cursor-selected),visible_height},selection);
    if(ok)ok=ui_text_scaled(c,font,pos,buffer,first,text,scale);
    if(ok)ok=ui_text_scaled(c,font,{pos.x+prefix,pos.y},p.storage,p.length,text,scale);
    if(ok)ok=ui_text_scaled(c,font,{pos.x+prefix+composition,pos.y},buffer+last,length-last,text,scale);
    const float line=fminf(width,visible_height);
    if(ok)ok=ui_fill(c,{pos.x+prefix,pos.y+visible_height-line,composition,line},caret_color);
    if(ok)ok=ui_fill(c,{pos.x+cursor,pos.y,width,visible_height},caret_color);
    const bool popped=ui_pop_clip(c);return ok&&popped;
}
bool detail::text_edit_draw(UiContext *c,const UiTextEditState &edit,UiRect inner,const UiFont &font,float scale,float width,
                            const char *buffer,size_t length,bool focused,UiColor text,UiColor selection,UiColor caret_color,const Preedit *preedit,UiTextInputArea *area){
    if(!rect_valid(inner)||!font_metrics_valid(font)||!isfinite(scale)||scale<=0||!isfinite(width)||width<=0||
       !color_valid(text)||!color_valid(selection)||!color_valid(caret_color))return false;
    if(inner.width<=0||inner.height<=0)return true;
    if(focused&&preedit&&preedit->length)return draw_preedit(c,edit,inner,font,scale,width,buffer,length,text,selection,caret_color,*preedit,area);
    UiTextEditState state=edit;
    if(focused&&!reveal(state,inner,font,buffer,length,scale,width))return false;
    const float scroll=focused?state.scroll:0;
    const float height=font.line_height*scale;
    if(!isfinite(height))return false;
    const UiPoint pos{inner.x-scroll,inner.y+fmaxf(0,(inner.height-height)*.5f)};
    const float caret=focused?position(font,buffer,state.cursor,scale):0;
    if(area&&focused)publish_area(inner,c->clips[c->clip_count-1],caret-scroll,area);
    if(!ui_push_clip(c,inner))return false;
    bool ok=true;
    if(focused&&state.anchor!=state.cursor){const float anchor=position(font,buffer,state.anchor,scale);
        ok=ui_fill(c,{pos.x+fminf(caret,anchor),pos.y,fabsf(caret-anchor),fminf(height,inner.height)},selection);
    }
    if(ok)ok=ui_text_scaled(c,font,pos,buffer,length,text,scale);
    if(ok&&focused)ok=ui_fill(c,{pos.x+caret,pos.y,width,fminf(height,inner.height)},caret_color);
    const bool popped=ui_pop_clip(c);return ok&&popped;
}
} // namespace veingine::ui
