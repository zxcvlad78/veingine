#include "text_history.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::ui {
struct EditDelta {
    size_t start,removed,inserted,offset;
    UiTextEditState before,after;
};
struct UiTextHistory {
    EditDelta *records;
    char *bytes;
    const char *buffer;
    size_t capacity,length;
    uint64_t fingerprint;
    size_t byte_capacity,byte_head,used;
    uint32_t record_capacity,head,count,applied;
};
namespace {
void clear(UiTextHistory &h){h.head=h.count=h.applied=0;h.byte_head=h.used=0;}
size_t wrap(size_t at,size_t count,size_t capacity){
    // Both at < capacity and count <= capacity by construction.
    return count>=capacity-at?count-(capacity-at):at+count;
}
EditDelta &record(UiTextHistory &h,uint32_t index){
    return h.records[wrap(h.head,index,h.record_capacity)];
}
size_t total(const EditDelta &r){return r.removed+r.inserted;}
void write_bytes(UiTextHistory &h,size_t at,const char *src,size_t bytes){
    if(!bytes)return;
    const size_t tail=h.byte_capacity-at,first=bytes<tail?bytes:tail;
    memcpy(h.bytes+at,src,first);
    if(bytes>first)memcpy(h.bytes,src+first,bytes-first);
}
void read_bytes(const UiTextHistory &h,size_t at,char *dst,size_t bytes){
    if(!bytes)return;
    const size_t tail=h.byte_capacity-at,first=bytes<tail?bytes:tail;
    memcpy(dst,h.bytes+at,first);
    if(bytes>first)memcpy(dst+first,h.bytes,bytes-first);
}
bool equal_bytes(const UiTextHistory &h,size_t at,const char *text,size_t bytes){
    if(!bytes)return true;
    const size_t tail=h.byte_capacity-at,first=bytes<tail?bytes:tail;
    return !memcmp(h.bytes+at,text,first)&&(bytes==first||!memcmp(h.bytes,text+first,bytes-first));
}
// Fingerprint is an additional accidental-external-edit guard, not an
// identity or a security boundary. Explicit reset on external writes remains
// the ownership contract; rebind also clears old history automatically.
bool synchronize(UiTextHistory &h,const char *buffer,size_t cap,size_t length){
    const auto digest=ui_id(buffer);
    const bool match=h.buffer==buffer&&h.capacity==cap&&h.length==length&&h.fingerprint==digest;
    const bool stale=h.buffer&&!match;
    if(!match){clear(h);h.buffer=buffer;h.capacity=cap;h.length=length;h.fingerprint=digest;}
    return !stale;
}
void update_binding(UiTextHistory &h,const char *buffer,size_t length){
    h.length=length;h.fingerprint=ui_id(buffer);
}
}
UiTextHistory *ui_text_history_create(uint32_t records,size_t bytes){
    if(!records||!bytes||size_t(records)>(SIZE_MAX-sizeof(UiTextHistory))/sizeof(EditDelta)||
       bytes>SIZE_MAX-sizeof(UiTextHistory)-size_t(records)*sizeof(EditDelta))return nullptr;
    static_assert(alignof(UiTextHistory)>=alignof(EditDelta));
    const size_t record_bytes=size_t(records)*sizeof(EditDelta);
    auto *h=static_cast<UiTextHistory *>(malloc(sizeof(UiTextHistory)+record_bytes+bytes));
    if(!h)return nullptr;
    *h={};
    h->records=reinterpret_cast<EditDelta *>(h+1);
    h->bytes=reinterpret_cast<char *>(h->records)+record_bytes;
    h->record_capacity=records;h->byte_capacity=bytes;return h;
}
void ui_text_history_destroy(UiTextHistory *h){free(h);}
void ui_text_history_reset(UiTextHistory *h){
    if(h){clear(*h);h->buffer=nullptr;h->capacity=h->length=0;h->fingerprint=0;}
}
UiTextHistoryStats ui_text_history_stats(const UiTextHistory *h){
    return h?UiTextHistoryStats{h->applied,h->count-h->applied,h->used,
           sizeof(*h)+size_t(h->record_capacity)*sizeof(EditDelta)+h->byte_capacity}:UiTextHistoryStats{};
}
UiHistoryResult detail::history_begin(HistoryBatch &batch,const char *buffer,size_t cap,size_t length,
                                    size_t first,size_t removed,size_t inserted,const UiTextEditState &before){
    auto *h=batch.history;
    if(!h)return UiHistoryResult::None;
    if(!batch.admitted){synchronize(*h,buffer,cap,length);batch.admitted=true;}
    // A real edit that cannot fit is still allowed, but previous history
    // cannot cross an unrecorded mutation. Clear both undo and redo.
    if(removed>h->byte_capacity||inserted>h->byte_capacity-removed){
        clear(*h);return UiHistoryResult::Budget;
    }
    const size_t need=removed+inserted;
    while(h->count>h->applied){h->used-=total(record(*h,h->count-1));--h->count;}
    while(h->count==h->record_capacity||need>h->byte_capacity-h->used){
        const auto &old=record(*h,0);const size_t bytes=total(old);
        h->byte_head=wrap(h->byte_head,bytes,h->byte_capacity);
        h->head=uint32_t(wrap(h->head,1,h->record_capacity));
        h->used-=bytes;--h->count;--h->applied;
    }
    const size_t offset=wrap(h->byte_head,h->used,h->byte_capacity);
    record(*h,h->count++)={first,removed,inserted,offset,before,{}};
    h->applied=h->count;h->used+=need;
    write_bytes(*h,offset,buffer+first,removed);
    return UiHistoryResult::Recorded;
}
void detail::history_end(HistoryBatch &batch,UiHistoryResult result,const char *buffer,const UiTextEditState &after){
    if(result==UiHistoryResult::Recorded){
        auto &h=*batch.history;
        auto &r=record(h,h.count-1);
        write_bytes(h,wrap(r.offset,r.removed,h.byte_capacity),buffer+r.start,r.inserted);
        r.after=after;
    }
}
void detail::history_finish(HistoryBatch &batch,const char *buffer,size_t length){
    if(batch.admitted)update_binding(*batch.history,buffer,length);
}
UiHistoryResult detail::history_replay(UiTextHistory *h,char *buffer,size_t cap,size_t &length,UiTextEditState &state,bool redo){
    if(!h)return UiHistoryResult::Unavailable;
    if(!synchronize(*h,buffer,cap,length))return UiHistoryResult::Stale;
    if(redo?h->applied==h->count:!h->applied)return UiHistoryResult::Empty;
    const auto &r=record(*h,redo?h->applied:h->applied-1);
    const size_t from=redo?r.removed:r.inserted,to=redo?r.inserted:r.removed;
    const size_t inserted_at=wrap(r.offset,r.removed,h->byte_capacity);
    const size_t expected=redo?r.offset:inserted_at, replacement=redo?inserted_at:r.offset;
    // Do not touch the text or selection unless the entire replay is admitted.
    if(r.start>length||from>length-r.start||to>cap-1-(length-from)||
       !equal_bytes(*h,expected,buffer+r.start,from)){
        clear(*h);return UiHistoryResult::Stale;
    }
    memmove(buffer+r.start+to,buffer+r.start+from,length-r.start-from+1);
    read_bytes(*h,replacement,buffer+r.start,to);
    length=length-from+to;state=redo?r.after:r.before;
    if(redo)++h->applied;else --h->applied;
    update_binding(*h,buffer,length);
    return redo?UiHistoryResult::Redone:UiHistoryResult::Undone;
}
}
