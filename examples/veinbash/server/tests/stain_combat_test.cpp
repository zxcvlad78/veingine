#include "assets.hpp"
#include "transport.hpp"
#include "../../tests/support/combat_fixture.hpp"
#include "simulation/surface/stain_runtime.hpp"
#include "simulation/surface/stain_checkpoint.hpp"
#include "content/match_config.hpp"
#include "veingine/assets/binary.hpp"
#include "../../tests/asset_wait.hpp"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
namespace v=veingine::examples::veinbash;namespace s=v::server;namespace e=veingine::ecs;namespace f=v::surface;namespace a=veingine::assets;namespace schema=veingine::schema;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"Stain combat line %d: %s\n",__LINE__,#x);return 1;}}while(0)
namespace {
struct Inputs {a::AssetServer *server{};const v::MatchConfig *config{};const v::EconomyContent *economy{};const v::EnvironmentConfig *weather{};};
bool inputs(Inputs *out,const char *root,const v::ContentLimits &limits){
    // Test-only independent pinned role leases for direct match_load_file
    // candidate rollback assertions. The active server session is untouched.
    out->server=a::asset_server_create({root,8,4,4,1,1024,16u<<20,32u<<20,4096});if(!out->server)return false;
    const a::AssetLoader loaders[]{v::match_config_loader(),v::economy_content_asset_loader(&limits),v::environment_config_loader()};
    const char *names[]{"mods/typed_anatomy/match.lua","economy.lua","environment.lua"};const void *values[3]{};
    a::AssetTypeId types[3]{};a::AssetHandle handles[3]{};
    for(uint32_t i=0;i<3;++i)if(a::asset_register(out->server,loaders[i],&types[i])!=a::ASSET_OK||
        a::asset_request(out->server,types[i],names[i],0,&handles[i])!=a::ASSET_OK)return false;
    for(auto h:handles){a::AssetInfo info{};if(!veinbash_test::wait_asset(out->server,h,&info,5000)||info.state!=a::ASSET_READY)return false;}
    for(uint32_t i=0;i<3;++i){values[i]=a::asset_get(out->server,handles[i],types[i]);if(!values[i])return false;}
    out->config=static_cast<const v::MatchConfig *>(values[0]);out->economy=static_cast<const v::EconomyContent *>(values[1]);out->weather=static_cast<const v::EnvironmentConfig *>(values[2]);return true;
}
bool same(const v::MatchRuntime &a,const v::MatchRuntime &b){
    f::StainRecord x[16]{},y[16]{};f::StainClock cx{},cy{};uint32_t nx{},ny{};
    if(a.tick!=b.tick||a.step_ns!=b.step_ns||!f::stain_capture(v::stain_runtime_state(a.stains),x,16,&nx,&cx)||
       !f::stain_capture(v::stain_runtime_state(b.stains),y,16,&ny,&cy)||nx!=ny||cx.simulation_ns!=cy.simulation_ns||cx.rain_ns!=cy.rain_ns||
       cx.last_batch_ns!=cy.last_batch_ns||cx.rain_fraction!=cy.rain_fraction||cx.has_batch!=cy.has_batch)return false;
    for(uint32_t i=0;i<nx;++i){const auto &p=x[i],&q=y[i];if(p.key.cell!=q.key.cell||p.key.subcell!=q.key.subcell||p.key.fluid!=q.key.fluid||
        p.surface!=q.surface||p.volume_ul!=q.volume_ul||p.wet_ul!=q.wet_ul||p.dry_remainder_ns!=q.dry_remainder_ns||
        p.wash_remainder_ns!=q.wash_remainder_ns||p.last_deposit_ns!=q.last_deposit_ns)return false;}
    return true;
}
uint64_t get64(const uint8_t *p){return uint64_t(a::read_u32_le(p))|(uint64_t(a::read_u32_le(p+4))<<32);}
// Find portable section by its shared descriptor, not by an invented layout
// for StainRecord/clock bytes. The envelope is the documented MatchSave header.
uint8_t *section(uint8_t *data,size_t bytes,const schema::Schema &sc,uint32_t *count,size_t *width){
    if(bytes<48||!schema::schema_wire_size(sc,width)||!*width)return nullptr;
    size_t off=48;while(off+24<=bytes){const uint64_t len=get64(data+off+16);if(len>bytes-off-24)return nullptr;
        if(get64(data+off+8)==schema::schema_wire_signature(sc)){*count=a::read_u32_le(data+off+4);return len==uint64_t(*count)*(*width)?data+off+24:nullptr;}
        off+=24+size_t(len);}
    return nullptr;
}
bool write_fixture(const char *path,uint8_t *data,size_t bytes){
    a::write_u32_le(data+36,a::crc32c(data+48,bytes-48));FILE *fp=fopen(path,"wb");if(!fp)return false;
    const bool ok=fwrite(data,1,bytes,fp)==bytes;return fclose(fp)==0&&ok;
}
bool wait_damage(v::MatchRuntime &m,e::EcsEntity target){
    const float hp=v::world_health(m.world,target);
    for(uint64_t t=0;t<90000000000ULL/m.step_ns;++t){if(!v::match_tick(&m))return false;if(v::world_health(m.world,target)<hp)return true;}
    return false;
}
bool samples(const v::MatchRuntime &m,f::StainRecord (&rows)[16],uint32_t expected,uint32_t total,uint32_t *wet=nullptr){
    uint32_t count{},volume{},moisture{};f::StainClock clock{};
    if(!f::stain_capture(v::stain_runtime_state(m.stains),rows,16,&count,&clock)||count!=expected||clock.simulation_ns!=m.tick*m.step_ns||clock.last_batch_ns!=clock.simulation_ns||!f::stain_valid(v::stain_runtime_state(m.stains)))return false;
    for(uint32_t i=0;i<count;++i){volume+=rows[i].volume_ul;moisture+=rows[i].wet_ul;}
    if(wet)*wet=moisture;
    return volume==total;
}
}
int main(int argc,char **argv){
    CHECK(argc==4||argc==5);const bool tissue=!strcmp(argv[3],"tissue"),none=!strcmp(argv[3],"no-fluid"),reject=!strcmp(argv[3],"reject");
    s::Options opts{};opts.root=argv[1];opts.catalog="session_catalog.lua";opts.map="reach_of_the_fallen";const char *selected[]{"typed_anatomy"};opts.mods=selected;opts.mod_count=1;
    volatile sig_atomic_t stop{};s::MatchSession session{};
    if(reject){CHECK(!s::session_open(&session,opts,&stop)&&!session.match);puts("Unknown authored fluid rejected before match publication.");return 0;}
    CHECK(s::session_open(&session,opts,&stop));auto &m=*session.match;auto &w=m.world;CHECK(m.stains);
    const char *seat[]{"covenant"};uint16_t refused_port=123;
    CHECK(!s::transport_open(session.match,{0,seat,1,session.authority_fingerprint},&refused_port)&&refused_port==123);
    const auto blunt=veinbash_test::subject(m,"roadwarden",1),sever=veinbash_test::subject(m,"ash_wolf",1),first=veinbash_test::subject(m,"roadwarden",0),second=veinbash_test::subject(m,"salvager",0);
    CHECK(blunt.generation&&sever.generation&&first.generation&&second.generation);
    CHECK(veinbash_test::order(m,blunt,{v::ORDER_ATTACK,{},first})&&wait_damage(m,first)&&v::world_corpse(w,first));
    f::StainRecord rows[16]{};uint32_t wet{};const uint32_t first_volume=tissue?16u:0u;
    CHECK(samples(m,rows,tissue?1:0,first_volume,&wet)&&wet==first_volume&&f::stain_clock(v::stain_runtime_state(m.stains)).rain_ns==0);
    if(tissue){uint32_t cell{};const auto *p=veinbash_test::position(w,first);CHECK(p&&v::map_world_to_cell(w.map,p->translation.x,p->translation.z,&cell)&&rows[0].key.cell==cell);}
    CHECK(veinbash_test::order(m,sever,{v::ORDER_ATTACK,{},second})&&wait_damage(m,second)&&v::world_alive(w,second));
    CHECK(samples(m,rows,tissue?1:0,first_volume)); // partial joint, no tissue or direct cut
    CHECK(wait_damage(m,second)&&v::world_corpse(w,second));
    const uint32_t total=first_volume+(none?0u:40u),count=(tissue?1u:0u)+(none?0u:1u);
    CHECK(samples(m,rows,count,total,&wet)&&f::stain_clock(v::stain_runtime_state(m.stains)).rain_ns==0);
    if(!none){uint32_t cell{};const auto *p=veinbash_test::position(w,second);CHECK(p&&v::map_world_to_cell(w.map,p->translation.x,p->translation.z,&cell));bool found=false;for(uint32_t i=0;i<count;++i)found|=rows[i].key.cell==cell&&rows[i].volume_ul==40&&rows[i].wet_ul==40;CHECK(found);}
    Inputs in{};CHECK(inputs(&in,argv[1],session.limits));const auto fingerprint=session.authority_fingerprint;
    const auto *content=m.world.content;const auto limits=opts.save_limits;
    auto load=[&](v::MatchRuntime **slot,const char *path,uint64_t id,const v::MatchConfig &cfg){return v::match_load_file(slot,path,id,limits,content,in.economy,in.weather,cfg);};
    CHECK(v::match_save_file(m,argv[2],fingerprint,limits)==v::MATCH_SAVE_OK);
    if(argc==5)CHECK(v::match_save_file(m,argv[4],fingerprint,limits)==v::MATCH_SAVE_OK);
    v::MatchRuntime *shadow=nullptr;CHECK(load(&shadow,argv[2],fingerprint,*in.config)==v::MATCH_SAVE_OK&&shadow&&same(m,*shadow));
    // Actual CRC-valid malformed snapshot rows must be rejected before the
    // old live candidate is swapped. Test fixture only; no user save edits.
    char broken[1024]{};const int path_length=snprintf(broken,sizeof(broken),"%s.invalid",argv[2]);CHECK(path_length>0&&size_t(path_length)<sizeof(broken));
    FILE *fp=fopen(argv[2],"rb");CHECK(fp&&fseek(fp,0,SEEK_END)==0);const auto size=ftell(fp);
    CHECK(size>48&&fseek(fp,0,SEEK_SET)==0);auto *bytes=static_cast<uint8_t *>(malloc(size_t(size)));CHECK(bytes&&fread(bytes,1,size_t(size),fp)==size_t(size)&&fclose(fp)==0);
    CHECK(a::read_u32_le(bytes+8)==2);uint32_t clock_count{},row_count{};size_t cw{},rw{};
    auto *clock_bytes=section(bytes,size_t(size),v::stain_clock_schema,&clock_count,&cw);
    auto *row_bytes=section(bytes,size_t(size),v::stain_record_schema,&row_count,&rw);
    CHECK(clock_bytes&&clock_count==1&&row_bytes&&row_count==count);
    auto reject_case=[&](const char *why){auto *old=shadow;const auto result=load(&shadow,broken,fingerprint,*in.config);
        if(result!=v::MATCH_SAVE_INVALID||shadow!=old||!same(m,*shadow)){fprintf(stderr,"Stain rejection failed: %s (%u)\n",why,unsigned(result));return false;}return true;};
    v::StainClockRow native_clock{};CHECK(schema::schema_wire_decode(v::stain_clock_schema,clock_bytes,cw,&native_clock));
    auto changed=native_clock;changed.simulation_ns+=m.step_ns;
    CHECK(schema::schema_wire_encode(v::stain_clock_schema,&changed,clock_bytes,cw)&&write_fixture(broken,bytes,size_t(size))&&reject_case("foreign tick"));
    changed=native_clock;changed.last_batch_ns-=m.step_ns;
    CHECK(schema::schema_wire_encode(v::stain_clock_schema,&changed,clock_bytes,cw)&&write_fixture(broken,bytes,size_t(size))&&reject_case("stale batch"));
    changed=native_clock;changed.rain_fraction=UINT16_MAX;
    auto primitive_clock=v::stain_clock_schema;primitive_clock.validate=nullptr; // malformed test only, retain same field codec
    CHECK(schema::schema_wire_encode(primitive_clock,&changed,clock_bytes,cw)&&write_fixture(broken,bytes,size_t(size))&&reject_case("invalid rain fraction"));
    CHECK(schema::schema_wire_encode(v::stain_clock_schema,&native_clock,clock_bytes,cw));
    if(count){f::StainRecord original{};CHECK(schema::schema_wire_decode(v::stain_record_schema,row_bytes,rw,&original));
        auto invalid=original;invalid.key.cell=UINT32_MAX;
        CHECK(schema::schema_wire_encode(v::stain_record_schema,&invalid,row_bytes,rw)&&write_fixture(broken,bytes,size_t(size))&&reject_case("invalid cell"));
        invalid=original;invalid.surface=in.config->stains.deck;CHECK(invalid.surface!=original.surface);
        CHECK(schema::schema_wire_encode(v::stain_record_schema,&invalid,row_bytes,rw)&&write_fixture(broken,bytes,size_t(size))&&reject_case("valid other material on wrong physical surface"));
        invalid=original;invalid.key.fluid=UINT32_MAX;
        CHECK(schema::schema_wire_encode(v::stain_record_schema,&invalid,row_bytes,rw)&&write_fixture(broken,bytes,size_t(size))&&reject_case("foreign fluid"));
        invalid=original;invalid.wet_ul=invalid.volume_ul+1;
        CHECK(schema::schema_wire_encode(v::stain_record_schema,&invalid,row_bytes,rw)&&write_fixture(broken,bytes,size_t(size))&&reject_case("wet exceeds volume"));
        CHECK(schema::schema_wire_encode(v::stain_record_schema,&original,row_bytes,rw));
        if(count>1){memcpy(row_bytes+rw,row_bytes,rw);CHECK(write_fixture(broken,bytes,size_t(size))&&reject_case("duplicate canonical key"));}
    }
    free(bytes);CHECK(unlink(broken)==0);auto *old=shadow;
    CHECK(load(&shadow,argv[2],fingerprint^1,*in.config)==v::MATCH_SAVE_INVALID&&shadow==old&&same(m,*shadow));
    auto reduced=*in.config;reduced.stains.budget=1;
    CHECK(load(&shadow,argv[2],fingerprint,reduced)==v::MATCH_SAVE_UNSUPPORTED&&shadow==old&&same(m,*shadow));
    if(count>1){reduced=*in.config;reduced.stains.max_marks=1;CHECK(load(&shadow,argv[2],fingerprint,reduced)==v::MATCH_SAVE_INVALID&&shadow==old&&same(m,*shadow));}
    // Actual fixed ticks and authored clear interval: no replay/duplicate
    // marks from retained bodies. Compare every canonical row/clock in the
    // original and independently restored match throughout drying/washing.
    auto step=[&](){return v::match_tick(&m)&&v::match_tick(shadow)&&same(m,*shadow);};
    for(uint64_t i=0;i<1000000000ULL/m.step_ns;++i)CHECK(step());
    CHECK(samples(m,rows,count,total,&wet)&&wet==0&&f::stain_clock(v::stain_runtime_state(m.stains)).rain_ns==0);
    const auto dry_tick=m.tick;for(uint64_t i=0;i<15000000000ULL/m.step_ns&&!f::stain_clock(v::stain_runtime_state(m.stains)).rain_ns;++i)CHECK(step());
    CHECK(m.tick>dry_tick&&f::stain_clock(v::stain_runtime_state(m.stains)).rain_ns>0);
    // Resume again during fractional rain exposure, before washing ends.
    for(uint64_t i=0;i<1000000000ULL/m.step_ns&&!f::stain_clock(v::stain_runtime_state(m.stains)).rain_fraction;++i)CHECK(step());
    const auto fraction=f::stain_clock(v::stain_runtime_state(m.stains)).rain_fraction;CHECK(fraction&&(!count||f::stain_count(v::stain_runtime_state(m.stains))));
    CHECK(v::match_save_file(m,argv[2],fingerprint,limits)==v::MATCH_SAVE_OK&&load(&shadow,argv[2],fingerprint,*in.config)==v::MATCH_SAVE_OK&&same(m,*shadow));
    for(uint64_t i=0;i<5000000000ULL/m.step_ns&&f::stain_count(v::stain_runtime_state(m.stains));++i)CHECK(step());
    CHECK(samples(m,rows,0,0)&&same(m,*shadow));
    printf("Actual typed stain %s: clipped tissue=%u, direct cut=%u, marks=%u, exact wet/dry and fractional rain save/resume (%u), malformed state atomic rejection; washed tick=%llu PASS\n",argv[3],first_volume,none?0u:40u,count,unsigned(fraction),static_cast<unsigned long long>(m.tick));
    v::match_destroy(shadow);a::asset_server_destroy(in.server);s::session_close(&session);return 0;
}
