#pragma once
#include "veingine/ui/context.hpp"
#include <string.h>
namespace clipboard_fixture {
struct State {
    const char *source{};
    size_t source_bytes{};
    char written[32]{};
    size_t written_bytes{};
    unsigned reads{},writes{},releases{};
    bool refuse_read{},refuse_write{},oversize{},throw_read{},throw_write{};
};
inline bool write(void *opaque,const char *text,size_t bytes) {
    auto &s=*static_cast<State *>(opaque);++s.writes;
    if(s.throw_write)throw 7;
    if(s.refuse_write||bytes>sizeof(s.written))return false;
    memcpy(s.written,text,bytes);s.written_bytes=bytes;return true;
}
inline bool read(void *opaque,size_t limit,veingine::ui::UiClipboardText *out) {
    auto &s=*static_cast<State *>(opaque);++s.reads;
    if(s.throw_read)throw 8;
    if(s.refuse_read)return false;
    *out={s.source,s.oversize?limit+1:s.source_bytes<limit?s.source_bytes:limit};return true;
}
inline void release(void *opaque,veingine::ui::UiClipboardText) noexcept {++static_cast<State *>(opaque)->releases;}
inline veingine::ui::UiClipboard adapter(State &s){return {&s,write,read,release};}
}
