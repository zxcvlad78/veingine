#include "text_preedit.hpp"
#include "veingine/algorithm/utf8.hpp"
#include <string.h>

namespace veingine::ui::detail {
void preedit_clear(Preedit &p){p.length=p.caret=p.selection_end=0;}
PreeditResult preedit_update(Preedit &p,const UiPreeditEvent &event){
    if(!event.updated)return PreeditResult::unchanged;
    if(!event.bytes){preedit_clear(p);return PreeditResult::cleared;}
    // No silent truncation or stale preview when the IME supplies a new value.
    if(!event.text||!p.storage||event.bytes>p.capacity||event.start< -1||event.length< -1){
        preedit_clear(p);return PreeditResult::rejected;
    }
    const bool cursor_known=event.start>=0;
    const uint64_t first=cursor_known?uint64_t(event.start):0;
    const uint64_t last=first+(event.length>0?uint64_t(event.length):0);
    if(!cursor_known&&event.length>0){preedit_clear(p);return PreeditResult::rejected;}
    size_t begin=0,end=0,offset=0,count=0;
    while(offset<event.bytes){
        if(cursor_known){
            if(count==first)begin=offset;
            if(count==last)end=offset;
        }
        const auto scalar=algorithm::utf8_scalar(event.text+offset,event.bytes-offset);
        if(!scalar.width||scalar.value<32||scalar.value==127){
            preedit_clear(p);return PreeditResult::rejected;
        }
        offset+=scalar.width;++count;
    }
    if(cursor_known){
        if(last>count){preedit_clear(p);return PreeditResult::rejected;}
        if(first==count)begin=offset;
        if(last==count)end=offset;
    }else begin=end=offset;
    memmove(p.storage,event.text,event.bytes);
    p.length=event.bytes;p.caret=begin;p.selection_end=end;
    return PreeditResult::updated;
}
void preedit_route(Preedit &p,UiInput &in,bool text_focused){
    if(in.preedit.updated){
        if(!text_focused||in.cancel_preedit||in.left_pressed||in.left_down)preedit_clear(p);
        else preedit_update(p,in.preedit);
        in.preedit={};
        // An editing event is never a commit or keyboard activation, even
        // if it is erroneously combined with a text/key/pointer event.
        in.text=nullptr;in.text_bytes=0;in.keys_pressed&=UI_SHIFT;
        return;
    }
    if(in.cancel_preedit){
        preedit_clear(p);in.text=nullptr;in.text_bytes=0;
        in.keys_pressed&=UI_ESCAPE|UI_SHIFT;
        return;
    }
    if(!text_focused||in.left_pressed||in.left_down){
        if(p.length){
            // A cancellation gesture must not also commit hidden bytes or
            // activate the old field through a combined input snapshot.
            in.text=nullptr;in.text_bytes=0;in.keys_pressed&=UI_SHIFT;
        }
        preedit_clear(p);
        return;
    }
    if(!p.length)return;
    if(in.text_bytes){
        preedit_clear(p);
        in.keys_pressed&=UI_SHIFT;
        return;
    }
    if(in.keys_pressed&UI_ESCAPE)preedit_clear(p);
    // The IME owns editing/navigation/activation keys while composing.
    in.keys_pressed&=UI_SHIFT;
}

}
