#include "../src/pair_history.hpp"
#include <stdio.h>
#include <stdlib.h>

namespace p=veingine::physics;
namespace d=veingine::physics::detail;
namespace e=veingine::ecs;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"pair_history: %s\n",label);exit(1);}}
int entity_cmp(e::EcsEntity a,e::EcsEntity b){
    if(a.index!=b.index)return a.index<b.index?-1:1;
    if(a.generation!=b.generation)return a.generation<b.generation?-1:1;
    return 0;
}
int pair_cmp(const void *lhs,const void *rhs){
    const auto &a=*static_cast<const d::ContactPair *>(lhs),&b=*static_cast<const d::ContactPair *>(rhs);
    const int first=entity_cmp(a.a,b.a);return first?first:entity_cmp(a.b,b.b);
}
uint32_t random32(uint32_t &x){x^=x<<13;x^=x>>17;x^=x<<5;return x;}
void shuffle(d::ContactPair *pairs,uint32_t count){
    uint32_t random=0xf5238a11u;
    for(uint32_t n=count;n>1;--n){const auto j=random32(random)%n;const auto t=pairs[n-1];pairs[n-1]=pairs[j];pairs[j]=t;}
}
void verify_snapshot(const d::ContactHistory &h,const d::ContactPair *oracle,uint32_t count){
    require(h.current_count==count,"snapshot count");
    for(uint32_t i=0;i<count;++i)require(pair_cmp(h.current+i,oracle+i)==0,"exact sorted generation-qualified row");
}
struct EventOracle {
    const d::ContactPair *previous,*current;
    uint32_t previous_count,current_count,old{},next{},visited{},begin{},persist{},end{};
};
bool compare_event(void *opaque,const p::PhysicsContactEvent3D &event){
    auto &o=*static_cast<EventOracle *>(opaque);
    require(o.old<o.previous_count||o.next<o.current_count,"unexpected event");
    int compare=0;
    if(o.old==o.previous_count)compare=1;
    else if(o.next==o.current_count)compare=-1;
    else compare=pair_cmp(o.previous+o.old,o.current+o.next);
    const auto expected=compare<0?o.previous[o.old]:o.current[o.next];
    const auto phase=compare<0?p::ContactPhase::end:compare>0?p::ContactPhase::begin:p::ContactPhase::persist;
    require(expected.a==event.a&&expected.b==event.b&&phase==event.phase,"exact ordered event and generation");
    if(compare<=0)++o.old;
    if(compare>=0)++o.next;
    if(compare<0)++o.end;else if(compare>0)++o.begin;else ++o.persist;
    ++o.visited;return true;
}
void verify_events(const d::ContactHistory &history,EventOracle *o){
    d::pair_history_visit(history,compare_event,o);
    require(o->old==o->previous_count&&o->next==o->current_count,"all event identities visited");
}
void capture(d::ContactHistory &h,const d::ContactPair *rows,uint32_t count){
    d::PairCapture c{&h};
    for(uint32_t i=0;i<count;++i){
        require(d::pair_capture_add(c,rows[i].a,rows[i].b),"admit pair");
        require(d::pair_capture_add(c,rows[i].b,rows[i].a),"unordered duplicate");
    }
    require(c.count==count,"unique pair count");
    d::pair_capture_clear_hash(c);require(d::pair_capture_can_commit(c),"valid step");d::pair_capture_commit(c);
}
void snapshot_case(uint32_t count,uint32_t groups){
    size_t bytes=0;d::ContactHistory *h=nullptr;require(d::pair_history_create(count,&bytes,&h)&&h,"allocate pair history");
    auto *rows=static_cast<d::ContactPair *>(malloc(size_t(count)*sizeof(d::ContactPair)));
    auto *previous=static_cast<d::ContactPair *>(malloc(size_t(count)*sizeof(d::ContactPair)));
    require(rows&&previous,"allocate independent oracle");
    for(uint32_t i=0;i<count;++i)rows[i]={{i%groups,UINT32_MAX-i%groups},{groups+i,i+1}};
    shuffle(rows,count);capture(*h,rows,count);
    qsort(rows,count,sizeof(*rows),pair_cmp);verify_snapshot(*h,rows,count);
    EventOracle initial{nullptr,rows,0,count};verify_events(*h,&initial);require(initial.begin==count,"initial begin events");
    for(uint32_t i=0;i<count;++i)previous[i]=rows[i];
    // Already sorted snapshot takes the ordered fast path.
    capture(*h,rows,count);verify_snapshot(*h,rows,count);
    EventOracle steady{previous,rows,count,count};verify_events(*h,&steady);require(steady.persist==count,"steady persist events");
    // Old-generation entries must end and replaced same-index entries begin.
    for(uint32_t i=0;i<count;++i)if(i%3==0)++rows[i].b.generation;
    shuffle(rows,count);capture(*h,rows,count);
    qsort(rows,count,sizeof(*rows),pair_cmp);verify_snapshot(*h,rows,count);
    const uint32_t replaced=(count+2)/3;
    EventOracle churn{previous,rows,count,count};verify_events(*h,&churn);
    require(churn.begin==replaced&&churn.end==replaced&&churn.persist==count-replaced,"generation replacement history");
    // 3D positive-separation existing_only hysteresis uses current snapshot
    // order, so only exact current generation can be retained.
    d::PairCapture c{h};auto absent=rows[0];++absent.b.generation;
    require(d::pair_capture_add(c,absent.a,absent.b,true)&&c.count==0,"reject new positive-gap pair");
    require(d::pair_capture_add(c,rows[0].b,rows[0].a,true)&&c.count==1,"retain existing exact positive-gap pair");
    d::pair_capture_clear_hash(c);d::pair_capture_commit(c);
    verify_snapshot(*h,rows,1);
    EventOracle filtered{rows,rows,count,1};verify_events(*h,&filtered);
    require(filtered.persist==1&&filtered.end==count-1&&!filtered.begin,"positive gap retains only existing");
    for(uint32_t i=0;i<h->hash_size;++i)require(h->hash[i]==0,"hash cleared");
    h->step=UINT64_MAX;require(!d::pair_capture_can_commit(c),"step overflow rejected");
    free(previous);free(rows);d::pair_history_destroy(h);
}
void capacity_case(){
    size_t bytes=0;d::ContactHistory *h=nullptr;require(d::pair_history_create(1,&bytes,&h),"bounded history");
    d::PairCapture c{h};require(d::pair_capture_add(c,{0,1},{1,1}),"first");
    require(d::pair_capture_add(c,{1,1},{0,1}),"duplicate at capacity");
    require(!d::pair_capture_add(c,{0,1},{2,1})&&c.count==1&&!h->current_count&&!h->step,"overflow does not publish");
    d::pair_capture_clear_hash(c);for(uint32_t i=0;i<h->hash_size;++i)require(h->hash[i]==0,"overflow hash clear");
    d::pair_history_destroy(h);
}
}
int main(){
    snapshot_case(1,1);snapshot_case(255,17);snapshot_case(256,16);
    snapshot_case(1024,1);snapshot_case(1024,1024);snapshot_case(100000,316);
    capacity_case();puts("Exact shared 2D/3D pair history: ordered, shuffled, size boundaries, generations, hysteresis, capacity PASS");
}
