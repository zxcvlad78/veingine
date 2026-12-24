#include "simulation/surface/stains.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
namespace s=veingine::examples::veinbash::surface;
namespace {
// Tiny test policy with known integer units; no production defaults.
constexpr s::StainRule rules[]{{0,0,100,10,20},{0,1,25,5,0},{1,0,50,0,0}};
s::StainConfig config(uint32_t marks=16){return {8,8,2,2,3,marks,1u<<20,rules,3};}
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Stains: %s\n",label);exit(1);}}
s::StainEvent event(uint32_t cell,uint32_t sub,uint32_t fluid,uint32_t surface,uint32_t ul){return {{cell,sub,fluid},surface,ul};}
bool equal(const s::StainRecord &a,const s::StainRecord &b){return a.key.cell==b.key.cell&&a.key.subcell==b.key.subcell&&a.key.fluid==b.key.fluid&&
    a.surface==b.surface&&a.volume_ul==b.volume_ul&&a.wet_ul==b.wet_ul&&a.dry_remainder_ns==b.dry_remainder_ns&&
    a.wash_remainder_ns==b.wash_remainder_ns&&a.last_deposit_ns==b.last_deposit_ns;}
bool equal(const s::StainClock &a,const s::StainClock &b){return a.simulation_ns==b.simulation_ns&&a.rain_ns==b.rain_ns&&a.last_batch_ns==b.last_batch_ns&&a.rain_fraction==b.rain_fraction&&a.has_batch==b.has_batch;}
s::StainRecord sample(s::StainState *state,s::StainKey key){s::StainRecord row{};require(s::stain_find(state,key,&row),"expected mark exists");return row;}
void same(s::StainState *a,s::StainState *b){
    s::StainRecord left[64]{},right[64]{};uint32_t x{},y{};s::StainClock cx{},cy{};
    require(s::stain_valid(a)&&s::stain_valid(b)&&s::stain_capture(a,left,64,&x,&cx)&&s::stain_capture(b,right,64,&y,&cy)&&x==y&&equal(cx,cy),"canonical state/clock/index agreement");
    for(uint32_t i=0;i<x;++i)require(equal(left[i],right[i]),"canonical rows equal independent of batch permutation or restore");
}
void policy(){
    auto c=config();require(s::stain_config_valid(c),"authored rule catalog");
    auto *state=s::stain_create(c);require(state&&s::stain_valid(state)&&s::stain_allocated_bytes(state)<=c.byte_budget,"bounded allocation");
    c.byte_budget=s::stain_allocated_bytes(state);auto *exact=s::stain_create(c);require(exact,"exact byte budget");s::stain_destroy(exact);
    --c.byte_budget;require(!s::stain_config_valid(c)&&!s::stain_create(c),"one byte less fails before allocation");
    c=config();c.columns=UINT32_MAX;require(!s::stain_config_valid(c),"cell count overflow");
    c=config();c.subcells_per_axis=UINT32_MAX;require(!s::stain_config_valid(c),"subcell count overflow");
    c=config();c.max_marks=UINT32_MAX;require(!s::stain_config_valid(c),"hash capacity overflow");
    c=config();s::StainRule invalid[2]{rules[0],rules[0]};c.rules=invalid;c.rule_count=2;require(!s::stain_config_valid(c),"duplicate rule rejected");
    uint16_t rain=77;require(!s::stain_rain_quantize(NAN,&rain)&&rain==77&&!s::stain_rain_quantize(INFINITY,&rain)&&!s::stain_rain_quantize(-.1f,&rain)&&
        !s::stain_rain_quantize(1.1f,&rain)&&s::stain_rain_quantize(0,&rain)&&rain==0&&s::stain_rain_quantize(.5f,&rain)&&rain==32768&&
        s::stain_rain_quantize(1,&rain)&&rain==UINT16_MAX,"finite normalized rain quantization");
    s::stain_destroy(state);
}
void merge_and_weather(){
    auto *a=s::stain_create(config()),*b=s::stain_create(config());require(a&&b,"two bounded states");
    const s::StainEvent source[]{event(4,1,0,0,30),event(4,1,0,0,30),event(4,1,1,0,20),event(7,3,0,1,UINT32_MAX),
        event(1,0,s::no_fluid,0,25),event(1,1,0,2,9),event(1,2,0,0,0)};
    s::StainEvent left[7]{},right[7]{};for(uint32_t i=0;i<7;++i){left[i]=source[i];right[i]=source[6-i];}
    s::StainApplyStats stats{};require(s::stain_apply(a,left,7,&stats)&&stats.inserted==3&&stats.skipped==3&&s::stain_apply(b,right,7),"merge duplicate spill, non-stainable/no fluid/zero ignored");same(a,b);
    const s::StainKey key{4,1,0};auto row=sample(a,key);require(row.volume_ul==60&&row.wet_ul==60&&sample(a,{7,3,0}).volume_ul==25,"same subcell merge by independent fluid and authored cap");
    auto duplicate=event(4,1,0,0,1);require(!s::stain_apply(a,&duplicate,1)&&!s::stain_apply(a,nullptr,0),"same instant held replay rejected");same(a,b);
    require(s::stain_advance(a,35,0)&&s::stain_advance(b,10,0)&&s::stain_advance(b,25,0),"fixed dry clock chunking");
    row=sample(a,key);require(row.volume_ul==60&&row.wet_ul==57&&row.dry_remainder_ns==5,"actual elapsed dry microlitres and exact remainder");same(a,b);
    require(s::stain_advance(a,25,32768)&&s::stain_advance(b,16,32768)&&s::stain_advance(b,9,32768),"cumulative fractional rain split");same(a,b);
    row=sample(a,key);require(row.volume_ul==60&&row.wet_ul==54&&row.wash_remainder_ns==12&&s::stain_clock(a).rain_ns==12,"half-rain exposure exact remainder");
    require(s::stain_advance(a,20,UINT16_MAX)&&s::stain_advance(b,20,UINT16_MAX),"full rain exposure");same(a,b);
    row=sample(a,key);require(row.volume_ul==59&&row.wet_ul==51&&row.wash_remainder_ns==12,"rain washes actual mass and wet component without resetting dry age");
    require(s::stain_advance(a,1000,0)&&s::stain_advance(b,1000,0),"dry completely without removing persistent dry mass");
    row=sample(a,key);require(row.volume_ul==59&&!row.wet_ul&&!row.dry_remainder_ns,"dry stain persists");
    auto spill=event(4,1,0,0,UINT32_MAX),spill2=spill;require(s::stain_apply(a,&spill,1,&stats)&&stats.merged==1&&s::stain_apply(b,&spill2,1),"actual second spill rewet and saturates");same(a,b);
    row=sample(a,key);require(row.volume_ul==100&&row.wet_ul==100&&row.last_deposit_ns==s::stain_clock(a).simulation_ns,"saturating retained volume, no overflow");
    require(s::stain_advance(a,2000,UINT16_MAX)&&s::stain_advance(b,2000,UINT16_MAX),"wash expiry heap removes elapsed marks");same(a,b);
    require(s::stain_count(a)==2&&!s::stain_find(a,key,&row)&&sample(a,{4,1,1}).volume_ul==20&&sample(a,{7,3,0}).volume_ul==25,"washable mark gone, authored persistent fluids/surfaces remain");
    s::stain_destroy(b);s::stain_destroy(a);
}
void budget_and_restore(){
    auto c=config(2);auto *a=s::stain_create(c),*b=s::stain_create(c);require(a&&b,"bounded eviction states");
    s::StainEvent first[]{event(1,0,1,0,1),event(2,0,1,0,3),event(3,0,1,0,5)},reverse[]{first[2],first[1],first[0]};s::StainApplyStats stats{};
    require(s::stain_apply(a,first,3,&stats)&&stats.inserted==3&&stats.evicted==1&&s::stain_apply(b,reverse,3),"canonical same-time eviction");same(a,b);
    s::StainRecord row{};require(!s::stain_find(a,{1,0,1},&row)&&sample(a,{2,0,1}).volume_ul==3&&sample(a,{3,0,1}).volume_ul==5,"deterministic canonical tie winners");
    require(s::stain_advance(a,1,0)&&s::stain_advance(b,1,0),"next commit instant");
    s::StainEvent next[]{event(0,0,1,0,9),event(3,0,1,0,7)},rev[]{next[1],next[0]};
    require(s::stain_apply(a,next,2,&stats)&&stats.merged==1&&stats.evicted==1&&s::stain_apply(b,rev,2),"merge existing key before admitting new keys");same(a,b);
    require(sample(a,{3,0,1}).volume_ul==12&&sample(a,{0,0,1}).volume_ul==9&&!s::stain_find(a,{2,0,1},&row),"newest retained state conserved");
    require(s::stain_advance(a,1,0)&&s::stain_advance(b,1,0),"new instant for cold validation");
    s::StainEvent bad[]{event(0,0,1,0,1),event(64,0,1,0,2)};require(!s::stain_apply(a,bad,2),"out of bounds batch leaves state unchanged");same(a,b);
    s::StainEvent conflicting[]{event(5,0,0,0,1),event(5,0,0,1,2)};require(!s::stain_apply(a,conflicting,2),"one key cannot report conflicting surfaces same commit");same(a,b);
    auto short_lived=event(4,0,0,0,1),other=short_lived;require(s::stain_apply(a,&short_lived,1,&stats)&&stats.dropped==1&&s::stain_apply(b,&other,1),"earliest washing candidate discarded instead of evicting persistent marks");same(a,b);
    uint32_t count{};s::StainClock clock{};s::StainRecord rows[2]{};
    require(s::stain_capture(a,nullptr,0,&count,&clock)&&count==2&&!s::stain_capture(a,rows,1,&count,&clock)&&!count&&s::stain_capture(a,rows,2,&count,&clock),"query and preflight canonical capture capacity");
    auto *restored=s::stain_restore(c,clock,rows,count);require(restored,"canonical unpublished restore");same(a,restored);
    auto invalid=clock;invalid.rain_ns=invalid.simulation_ns+1;require(!s::stain_restore(c,invalid,rows,count),"invalid rain clock rejected");
    invalid=clock;invalid.rain_fraction=UINT16_MAX;require(!s::stain_restore(c,invalid,rows,count),"invalid residual rejected");
    s::StainRecord corrupt[2]{rows[1],rows[0]};require(!s::stain_restore(c,clock,corrupt,count),"unordered canonical rows rejected");
    corrupt[0]=corrupt[1]=rows[0];require(!s::stain_restore(c,clock,corrupt,count),"duplicate canonical rows rejected");
    corrupt[0]=rows[0];corrupt[1]=rows[1];corrupt[0].wet_ul=corrupt[0].volume_ul+1;require(!s::stain_restore(c,clock,corrupt,count),"invalid wet volume rejected");
    corrupt[0]=rows[0];corrupt[0].wash_remainder_ns=1;require(!s::stain_restore(c,clock,corrupt,count),"disabled wash cannot retain remainder");same(a,restored);
    require(s::stain_advance(a,19,12345)&&s::stain_advance(restored,19,12345),"restored next fixed step");
    auto later=event(3,0,1,0,1),later2=later;require(s::stain_apply(a,&later,1)&&s::stain_apply(restored,&later2,1),"restored deterministic subsequent committed events");same(a,restored);
    s::stain_destroy(restored);s::stain_destroy(b);s::stain_destroy(a);
}
void exposure_boundary(){
    const s::StainRule extreme[]{{0,0,1,UINT64_MAX,UINT64_MAX},{1,0,2,0,UINT64_MAX}};
    auto c=config(2);c.rules=extreme;c.rule_count=2;
    auto *state=s::stain_create(c);require(state,"extreme authored rate state");
    s::StainEvent events[]{event(0,0,0,0,1),event(0,1,1,0,2)};
    require(s::stain_apply(state,events,2)&&s::stain_advance(state,UINT64_MAX,UINT16_MAX)&&s::stain_valid(state),"exact full-rain uint64 clock boundary without arithmetic overflow");
    s::StainRecord row{};require(!s::stain_find(state,{0,0,0},&row)&&sample(state,{0,1,1}).volume_ul==1,"exact finite expiry distinguished from unrepresentable later expiry");
    const auto before=s::stain_clock(state);require(!s::stain_advance(state,1,0)&&equal(before,s::stain_clock(state)),"overflow rejection is atomic");s::stain_destroy(state);
}
void churn(){
    auto c=config(17);auto *a=s::stain_create(c);require(a,"bounded churn state");
    const auto bytes=s::stain_allocated_bytes(a);
    for(uint32_t i=0;i<2048;++i){
        require(s::stain_advance(a,1+i%9,uint16_t((i*1777u)&UINT16_MAX)),"bounded exposure advance");
        s::StainEvent events[]{event((i*17u)%64,i%4,0,0,1+i%100),event((i*13u+5)%64,i%4,1,0,1+i%50),event((i*17u)%64,i%4,0,0,2)};
        require(s::stain_apply(a,events,3)&&s::stain_valid(a)&&s::stain_count(a)<=c.max_marks&&s::stain_allocated_bytes(a)==bytes,"hash/heap churn invariants and exact fixed allocation");
    }
    s::StainRecord rows[17]{};uint32_t n{};s::StainClock now{};
    require(s::stain_capture(a,rows,17,&n,&now),"churn canonical capture");auto *b=s::stain_restore(c,now,rows,n);require(b,"churn canonical restore");same(a,b);
    require(!s::stain_advance(a,UINT64_MAX,0),"clock overflow leaves old state unchanged");same(a,b);
    printf("STAIN_CHURN batches=2048 capacity=%u retained=%u allocated_bytes=%zu exact_restore=1\n",c.max_marks,n,bytes);
    s::stain_destroy(b);s::stain_destroy(a);
}
void high_water(){
    // Explicit synthetic logical mark load, not a fully simulated/rendered
    // match or a claimed 100,000-actor benchmark.
    constexpr uint32_t marks=100000;
    auto c=config(marks);c.columns=512;c.rows=512;c.byte_budget=16u<<20;
    auto *state=s::stain_create(c);require(state,"large authored mark budget");
    const auto bytes=s::stain_allocated_bytes(state);
    auto *events=static_cast<s::StainEvent *>(malloc(size_t(marks)*sizeof(s::StainEvent)));
    auto *rows=static_cast<s::StainRecord *>(malloc(size_t(marks)*sizeof(s::StainRecord)));
    require(events&&rows,"explicit caller-owned bounded batch and capture storage");
    for(uint32_t i=0;i<marks;++i)events[i]=event(marks-1-i,0,0,0,1);
    s::StainApplyStats stats{};require(s::stain_apply(state,events,marks,&stats)&&stats.inserted==marks&&s::stain_count(state)==marks&&s::stain_valid(state),"100k reverse-order marks bounded and canonical index valid");
    uint32_t count{};s::StainClock clock{};
    require(s::stain_capture(state,rows,marks,&count,&clock)&&count==marks,"large sorted capture");
    for(uint32_t i=0;i<marks;++i)require(rows[i].key.cell==i&&rows[i].volume_ul==1,"exact stable logical row order");
    auto *restored=s::stain_restore(c,clock,rows,count);require(restored&&s::stain_valid(restored)&&s::stain_allocated_bytes(restored)==bytes,"large candidate restore same fixed budget");
    require(s::stain_advance(state,20,UINT16_MAX)&&s::stain_advance(restored,20,UINT16_MAX)&&!s::stain_count(state)&&!s::stain_count(restored)&&s::stain_valid(state)&&s::stain_valid(restored),"actual heap expiration of all elapsed marks without allocation growth");
    printf("STAIN_HIGH_WATER marks=%u retained_bytes=%zu caller_event_bytes=%zu canonical_capture_bytes=%zu washed=%u exact_restore=1\n",marks,bytes,size_t(marks)*sizeof(s::StainEvent),size_t(marks)*sizeof(s::StainRecord),marks);
    s::stain_destroy(restored);s::stain_destroy(state);free(rows);free(events);
}
}
int main(){policy();merge_and_weather();budget_and_restore();exposure_boundary();churn();high_water();puts("Sparse surface stains: deterministic fixed units, merge/drying/cumulative wash, bounded eviction and canonical candidate restore PASS");}
