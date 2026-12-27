#include "veingine/ui/context.hpp"
#include "veingine/ui/widgets.hpp"
#include "veingine/ui/interaction.hpp"
#include "veingine/ui/tree.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/component.hpp"
#include "clipboard_fixture.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(VEINGINE_UI_HISTORY_TEST_WRAP_ALLOC)
static size_t observed_allocations;
extern "C" void *__real_malloc(size_t);
extern "C" void *__real_calloc(size_t,size_t);
extern "C" void *__real_realloc(void *,size_t);
extern "C" void *__wrap_malloc(size_t n){++observed_allocations;return __real_malloc(n);}
extern "C" void *__wrap_calloc(size_t a,size_t b){++observed_allocations;return __real_calloc(a,b);}
extern "C" void *__wrap_realloc(void *p,size_t n){++observed_allocations;return __real_realloc(p,n);}
#endif
namespace {
using namespace veingine::ui;
using namespace veingine::ecs;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"text history:%d %s\n",__LINE__,#x);exit(1);} } while(0)
const UiGlyph glyphs[]{{63,5,8,0,7,6,{0,0,.1f,.1f}}};
const UiFont font{glyphs,1,12,9,1,63};
const UiRect viewport{0,0,120,100},box{0,0,80,30};
struct Immediate {
    UiContext *ctx;
    UiId id;
    UiTextHistory *history;
    char *text;
    size_t capacity;
};
Immediate make(char *text,size_t cap,uint32_t records,size_t bytes){
    Immediate f{ui_create({4096,128,8,1,{}}),ui_id("history"),nullptr,text,cap};
#if defined(VEINGINE_UI_HISTORY_TEST_WRAP_ALLOC)
    const size_t allocations=observed_allocations;
#endif
    f.history=ui_text_history_create(records,bytes);
#if defined(VEINGINE_UI_HISTORY_TEST_WRAP_ALLOC)
    CHECK(observed_allocations==allocations+1);
#endif
    CHECK(f.ctx&&f.history&&ui_text_focus(f.ctx,f.id)==UI_OK);return f;
}
void destroy(Immediate &f){ui_destroy(f.ctx);ui_text_history_destroy(f.history);}
UiEditResult run(Immediate &f,uint32_t keys=0,const char *typed=nullptr,const UiClipboard *clipboard=nullptr,bool focused=true){
    UiInput in{};in.keys_pressed=keys;in.text=typed;in.text_bytes=typed?strlen(typed):0;in.clipboard=clipboard;
    CHECK(ui_begin(f.ctx,viewport,in)==UI_OK);
    auto result=ui_text_input(f.ctx,f.id,box,font,f.text,f.capacity,f.history);
    CHECK(ui_end(f.ctx)==UI_OK&&result.focused==focused);return result;
}
void selection(Immediate &f,size_t first,size_t last){
    size_t a{},b{};CHECK(ui_text_selection(f.ctx,f.id,&a,&b)&&a==first&&b==last);
}
void expect(Immediate &f,uint32_t undo,uint32_t redo,size_t bytes){
    const auto stats=ui_text_history_stats(f.history);
    CHECK(stats.undo==undo&&stats.redo==redo&&stats.bytes==bytes);
}
void utf8_and_clipboard(){
    using namespace clipboard_fixture;
    char text[32]="A\xD0\x90" "B";
    auto f=make(text,sizeof(text),8,64);
    const auto memory=ui_stats(f.ctx).allocated_bytes,history_bytes=ui_text_history_stats(f.history).reserved_bytes;
    CHECK(run(f,UI_HOME).history==UiHistoryResult::None);
    run(f,UI_RIGHT);run(f,UI_SHIFT|UI_RIGHT);selection(f,1,3);
    auto r=run(f,0,"\xF0\x9F\x99\x82");
    CHECK(r.changed&&r.history==UiHistoryResult::Recorded&&!strcmp(text,"A\xF0\x9F\x99\x82" "B"));selection(f,5,5);
    expect(f,1,0,6);
    r=run(f,UI_UNDO|UI_ENTER,"ignored");
    CHECK(r.changed&&!r.submitted&&r.history==UiHistoryResult::Undone&&!strcmp(text,"A\xD0\x90" "B"));selection(f,1,3);
    expect(f,0,1,6);
    // Replacing a selection by the same filtered bytes preserves redo.
    r=run(f,0,"\xD0\x90");CHECK(r.history==UiHistoryResult::None);expect(f,0,1,6);
    r=run(f,UI_REDO);CHECK(r.history==UiHistoryResult::Redone&&!strcmp(text,"A\xF0\x9F\x99\x82" "B"));selection(f,5,5);
    r=run(f,UI_BACKSPACE);CHECK(r.history==UiHistoryResult::Recorded&&!strcmp(text,"AB"));selection(f,1,1);
    r=run(f,UI_UNDO);CHECK(r.history==UiHistoryResult::Undone&&!strcmp(text,"A\xF0\x9F\x99\x82" "B"));selection(f,5,5);
    CHECK(run(f,UI_REDO).history==UiHistoryResult::Redone&&!strcmp(text,"AB"));
    // Clipboard operations create one delta after actual success. Replays
    // must not invoke read/write/release or carry a pending submit.
    State state{};auto clip=adapter(state);run(f,UI_SELECT_ALL);
    state.refuse_write=true;
    CHECK(run(f,UI_CUT,nullptr,&clip).clipboard==UiClipboardResult::Failed);expect(f,2,0,10);
    state.refuse_write=false;
    r=run(f,UI_CUT,nullptr,&clip);CHECK(r.clipboard==UiClipboardResult::Cut&&r.history==UiHistoryResult::Recorded&&!text[0]);
    state.source="xy\n\xD0\x90";state.source_bytes=strlen(state.source);
    state.refuse_read=true;CHECK(run(f,UI_PASTE,nullptr,&clip).clipboard==UiClipboardResult::Failed);expect(f,3,0,12);
    state.refuse_read=false;
    r=run(f,UI_PASTE|UI_ENTER,nullptr,&clip);CHECK(r.changed&&!r.submitted&&r.clipboard==UiClipboardResult::Pasted&&r.history==UiHistoryResult::Recorded&&!strcmp(text,"xy\xD0\x90"));
    const auto reads=state.reads,writes=state.writes,releases=state.releases;
    CHECK(run(f,UI_UNDO,nullptr,&clip).history==UiHistoryResult::Undone&&!text[0]);
    CHECK(run(f,UI_UNDO,nullptr,&clip).history==UiHistoryResult::Undone&&!strcmp(text,"AB"));selection(f,0,2);
    CHECK(run(f,UI_REDO,nullptr,&clip).history==UiHistoryResult::Redone&&!text[0]);
    CHECK(run(f,UI_REDO,nullptr,&clip).history==UiHistoryResult::Redone&&!strcmp(text,"xy\xD0\x90"));
    CHECK(state.reads==reads&&state.writes==writes&&state.releases==releases);
    CHECK(run(f,UI_UNDO|UI_REDO).history==UiHistoryResult::Invalid);
    CHECK(run(f,UI_UNDO|UI_COPY,nullptr,&clip).history==UiHistoryResult::Invalid&&state.writes==writes);
    expect(f,4,0,16);
    CHECK(run(f,UI_UNDO).history==UiHistoryResult::Undone&&!text[0]);
    CHECK(run(f,0,"new").history==UiHistoryResult::Recorded&&!strcmp(text,"new"));expect(f,4,0,15);
    CHECK(run(f,UI_REDO).history==UiHistoryResult::Empty);
    // External same-length write outside the latest delta invalidates all history.
    run(f,UI_END);CHECK(run(f,0,"!").history==UiHistoryResult::Recorded);
    text[0]='N';CHECK(run(f,UI_UNDO).history==UiHistoryResult::Stale&&!strcmp(text,"New!"));expect(f,0,0,0);
    run(f,UI_END);CHECK(run(f,0,"?").history==UiHistoryResult::Recorded);
    char other[32]="other";f.text=other;
    CHECK(run(f,UI_UNDO).history==UiHistoryResult::Stale&&!strcmp(other,"other"));
    // Pressing elsewhere during an undo command cannot replay old focus or
    // submit/insert an unrelated event into it before focus is cleared.
    run(f,UI_END);CHECK(run(f,0,"!").history==UiHistoryResult::Recorded);
    UiInput outside{};outside.mouse={110,80};outside.left_pressed=outside.left_down=true;
    outside.keys_pressed=UI_UNDO|UI_ENTER;outside.text="bad";outside.text_bytes=3;
    CHECK(ui_begin(f.ctx,viewport,outside)==UI_OK);
    r=ui_text_input(f.ctx,f.id,box,font,other,sizeof(other),f.history);
    CHECK(ui_end(f.ctx)==UI_OK&&r.history==UiHistoryResult::None&&!r.changed&&!r.submitted&&!strcmp(other,"other!"));
    CHECK(ui_text_focus(f.ctx,0)==UI_OK);
    CHECK(run(f,UI_UNDO,nullptr,&clip,false).history==UiHistoryResult::None);
    CHECK(ui_stats(f.ctx).allocated_bytes==memory&&ui_text_history_stats(f.history).reserved_bytes==history_bytes);
    destroy(f);
}
void tiny_budget(){
    char text[32]="";auto f=make(text,sizeof(text),2,5);
    CHECK(run(f,0,"aa").history==UiHistoryResult::Recorded);
    CHECK(run(f,0,"bbb").history==UiHistoryResult::Recorded);expect(f,2,0,5);
    CHECK(run(f,0,"c").history==UiHistoryResult::Recorded);expect(f,2,0,4); // oldest evicted + circular wrap
    CHECK(run(f,UI_UNDO).history==UiHistoryResult::Undone&&!strcmp(text,"aabbb"));
    CHECK(run(f,UI_UNDO).history==UiHistoryResult::Undone&&!strcmp(text,"aa"));
    CHECK(run(f,UI_UNDO).history==UiHistoryResult::Empty);expect(f,0,2,4);
    CHECK(run(f,UI_REDO).history==UiHistoryResult::Redone&&!strcmp(text,"aabbb"));
    CHECK(run(f,0,"cc").history==UiHistoryResult::Recorded&&!strcmp(text,"aabbbcc"));expect(f,2,0,5);
    CHECK(run(f,UI_REDO).history==UiHistoryResult::Empty);
    CHECK(run(f,UI_SELECT_ALL,"123456").history==UiHistoryResult::Budget&&!strcmp(text,"123456"));
    expect(f,0,0,0);CHECK(run(f,UI_UNDO).history==UiHistoryResult::Empty);
    CHECK(run(f,0,"!").history==UiHistoryResult::Recorded);ui_text_history_reset(f.history);
    CHECK(run(f,UI_UNDO).history==UiHistoryResult::Empty&&!strcmp(text,"123456!"));
    CHECK(!ui_text_history_create(0,8)&&!ui_text_history_create(8,0)&&!ui_text_history_create(UINT32_MAX,SIZE_MAX));
    destroy(f);
}
void multi_action(){
    char text[32]="abcd";auto f=make(text,sizeof(text),8,32);
    run(f,UI_HOME);run(f,UI_RIGHT);run(f,UI_RIGHT);
    CHECK(run(f,UI_BACKSPACE|UI_DELETE,"X").history==UiHistoryResult::Recorded&&!strcmp(text,"aXd"));expect(f,3,0,3);
    CHECK(run(f,UI_UNDO).history==UiHistoryResult::Undone&&!strcmp(text,"ad"));
    CHECK(run(f,UI_UNDO).history==UiHistoryResult::Undone&&!strcmp(text,"acd"));
    CHECK(run(f,UI_UNDO).history==UiHistoryResult::Undone&&!strcmp(text,"abcd"));selection(f,2,2);
    CHECK(run(f,UI_REDO).history==UiHistoryResult::Redone&&!strcmp(text,"acd"));
    CHECK(run(f,UI_REDO).history==UiHistoryResult::Redone&&!strcmp(text,"ad"));
    CHECK(run(f,UI_REDO).history==UiHistoryResult::Redone&&!strcmp(text,"aXd"));
    auto *history=f.history;f.history=nullptr;
    auto r=run(f,UI_UNDO|UI_ENTER,"ignored");
    CHECK(r.history==UiHistoryResult::Unavailable&&!r.changed&&!r.submitted&&!strcmp(text,"aXd"));
    f.history=history;destroy(f);
}
void wrapped_utf8(){
    char text[32]{};auto f=make(text,sizeof(text),4,7);
    CHECK(run(f,0,"abcd").history==UiHistoryResult::Recorded);
    CHECK(run(f,0,"\xD0\x90").history==UiHistoryResult::Recorded);
    // The four-byte scalar straddles the circular arena end: one byte at
    // offset 6, three at offsets 0..2. The preceding edit remains live.
    CHECK(run(f,0,"\xF0\x9F\x99\x82").history==UiHistoryResult::Recorded);expect(f,2,0,6);
    CHECK(run(f,UI_UNDO).history==UiHistoryResult::Undone&&!strcmp(text,"abcd\xD0\x90"));
    CHECK(run(f,UI_UNDO).history==UiHistoryResult::Undone&&!strcmp(text,"abcd"));
    CHECK(run(f,UI_REDO).history==UiHistoryResult::Redone&&!strcmp(text,"abcd\xD0\x90"));
    CHECK(run(f,UI_REDO).history==UiHistoryResult::Redone&&!strcmp(text,"abcd\xD0\x90\xF0\x9F\x99\x82"));
    destroy(f);
}
uint32_t random(uint32_t &seed){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
struct OracleDelta {char before[32],after[32];size_t cost;};
void ring_differential(){
    constexpr uint32_t max_records=7;constexpr size_t max_bytes=19;
    char text[32]="abc";auto f=make(text,sizeof(text),max_records,max_bytes);
    OracleDelta oracle[max_records]{};uint32_t count=0,applied=0;size_t used=0;uint32_t seed=1234567;
#if defined(VEINGINE_UI_HISTORY_TEST_WRAP_ALLOC)
    const size_t allocations=observed_allocations;
#endif
    for(uint32_t step=0;step<3000;++step){
        const auto choice=random(seed)%7;
        if(choice==0){
            const auto r=run(f,UI_UNDO);
            if(applied){CHECK(r.history==UiHistoryResult::Undone);--applied;CHECK(!strcmp(text,oracle[applied].before));}
            else CHECK(r.history==UiHistoryResult::Empty);
        }else if(choice==1){
            const auto r=run(f,UI_REDO);
            if(applied<count){CHECK(r.history==UiHistoryResult::Redone&&!strcmp(text,oracle[applied].after));++applied;}
            else CHECK(r.history==UiHistoryResult::Empty);
        }else{
            const size_t length=strlen(text),first=random(seed)%(length+1);
            const size_t max_remove=length-first<5?length-first:5,removed=random(seed)%(max_remove+1);
            size_t inserted=random(seed)%6,room=sizeof(text)-1-(length-removed);
            if(inserted>room)inserted=room;
            char add[6]{};for(size_t i=0;i<inserted;++i)add[i]=char('d'+random(seed)%20);
            run(f,UI_HOME);for(size_t i=0;i<first;++i)run(f,UI_RIGHT);
            for(size_t i=0;i<removed;++i)run(f,UI_RIGHT|UI_SHIFT);
            char before[32]{},after[32]{};strcpy(before,text);memcpy(after,before,first);
            memcpy(after+first,add,inserted);strcpy(after+first+inserted,before+first+removed);
            const auto r=run(f,inserted?0u:UI_DELETE,inserted?add:nullptr);
            // Empty selection + the DELETE key removes one following byte.
            size_t cost=removed+inserted;
            if(!inserted&&!removed&&first<length){strcpy(after+first,before+first+1);cost=1;}
            CHECK(!strcmp(text,after));
            if(strcmp(before,after)){
                CHECK(r.history==UiHistoryResult::Recorded);
                while(count>applied){used-=oracle[count-1].cost;--count;}
                while(count==max_records||cost>max_bytes-used){
                    used-=oracle[0].cost;memmove(oracle,oracle+1,(count-1)*sizeof(*oracle));--count;--applied;
                }
                strcpy(oracle[count].before,before);strcpy(oracle[count].after,after);oracle[count].cost=cost;
                ++count;applied=count;used+=cost;
            }else CHECK(r.history==UiHistoryResult::None);
        }
        expect(f,applied,count-applied,used);
    }
#if defined(VEINGINE_UI_HISTORY_TEST_WRAP_ALLOC)
    CHECK(observed_allocations==allocations);
    puts("3000 random edit/replay operations: zero observed malloc/calloc/realloc after reserve");
#endif
    printf("3000 random edit/replay ring operations, explicit capacity and wrap verified\n");
    destroy(f);
}
void retained(){
    auto *w=ecs_create({16,ui_component_count(),16});auto *tree=ui_tree_create({16,4,0});
    UiComponents ids{};CHECK(w&&tree&&ui_register_components(w,&ids)==ECS_OK);
    Node node{};node.position_type=PositionType::Absolute;node.width=px(40);node.height=px(30);
    EcsEntity a{},b{};CHECK(ui_node_spawn(w,ids,node,{},&a)==ECS_OK);node.left=px(50);CHECK(ui_node_spawn(w,ids,node,{},&b)==ECS_OK);
    char first[16]="first",second[16]="second";
    auto *ha=ui_text_history_create(5,64),*hb=ui_text_history_create(5,64);CHECK(ha&&hb);
    TextField fa{first,sizeof(first)},fb{second,sizeof(second)};fa.history=ha;fb.history=hb;
    const TextFont tf{&font,12};
    CHECK(ecs_add(w,a,ids.text_font,&tf)==ECS_OK&&ecs_add(w,b,ids.text_font,&tf)==ECS_OK&&ecs_add(w,a,ids.text_field,&fa)==ECS_OK&&ecs_add(w,b,ids.text_field,&fb)==ECS_OK);
    CHECK(ui_tree_layout(tree,w,ids,viewport)==TREE_OK);
    UiTreeRoute route{};
    auto apply=[&](uint32_t keys,const char *typed=nullptr){
        UiInput in{};in.keys_pressed=keys;in.text=typed;in.text_bytes=typed?strlen(typed):0;
        CHECK(ui_tree_interact(tree,in,&route)==TREE_OK);return route.history;
    };
    CHECK(ui_tree_focus(tree,a)==TREE_OK&&apply(UI_SELECT_ALL,"one")==UiHistoryResult::Recorded&&!strcmp(first,"one"));
    CHECK(apply(UI_TAB|UI_UNDO)==UiHistoryResult::None&&route.focused==b&&!strcmp(first,"one"));
    CHECK(apply(UI_UNDO)==UiHistoryResult::Empty&&!strcmp(second,"second"));
    CHECK(apply(UI_SELECT_ALL,"two")==UiHistoryResult::Recorded&&!strcmp(second,"two"));
    CHECK(apply(UI_UNDO|UI_ENTER,"ignored")==UiHistoryResult::Undone&&!strcmp(second,"second")&&route.keyboard_consumed&&!route.keyboard_target.generation);
    const auto *state=static_cast<const TextField *>(ecs_get_const(w,b,ids.text_field));
    CHECK(state&&state->changed&&!state->submitted&&state->edit.cursor==6&&state->edit.anchor==0);
    CHECK(ui_tree_focus(tree,a)==TREE_OK&&apply(UI_UNDO)==UiHistoryResult::Undone&&!strcmp(first,"first"));
    const Disabled disabled{true};CHECK(ecs_add(w,a,ids.disabled,&disabled)==ECS_OK&&ui_tree_layout(tree,w,ids,viewport)==TREE_OK);
    CHECK(apply(UI_REDO)==UiHistoryResult::None&&!strcmp(first,"first"));
    ui_tree_destroy(tree);ecs_destroy(w);ui_text_history_destroy(ha);ui_text_history_destroy(hb);
}
uint64_t clock_ns(){timespec t{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return uint64_t(t.tv_sec)*1000000000+uint64_t(t.tv_nsec);}
void benchmark(size_t length){
    const bool modes[]{false,true};for(bool enabled:modes){
        auto *text=static_cast<char *>(malloc(length+16));CHECK(text);memset(text,'x',length);text[length]=0;
        auto f=make(text,length+16,128,4096);
        auto *history=f.history;if(!enabled)f.history=nullptr;
        const auto start=clock_ns();constexpr uint32_t iterations=1000;
        for(uint32_t i=0;i<iterations;++i){
            UiInput in{};in.keys_pressed=UI_BACKSPACE;in.text="x";in.text_bytes=1;
            CHECK(ui_begin(f.ctx,viewport,in)==UI_OK);
            auto result=ui_text_input_update(f.ctx,f.id,box,font,text,length+16,f.history);
            CHECK(ui_end(f.ctx)==UI_OK&&result.changed);
        }
        CHECK(strlen(text)==length);
        printf("history %s %zu bytes, %u actual edit frames %.3f ms, digest %016llx, reserve %zu\n",
            enabled?"on":"off",length,iterations,double(clock_ns()-start)/1e6,
            static_cast<unsigned long long>(ui_id(text)),enabled?ui_text_history_stats(history).reserved_bytes:0);
        f.history=history;destroy(f);free(text);
    }
}
}
int main(int argc,char **argv){
    utf8_and_clipboard();tiny_budget();multi_action();wrapped_utf8();ring_differential();retained();
    if(argc==2&&!strcmp(argv[1],"--bench")){benchmark(32);benchmark(1024);benchmark(8192);}
    puts("Text history immediate/ECS UTF-8 bounded edit deltas and focus routes PASS");
}
