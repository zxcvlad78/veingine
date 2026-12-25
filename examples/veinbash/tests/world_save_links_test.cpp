#include "simulation/world/world_identity.hpp"
#include "simulation/world/world_save_links.hpp"
#include "content/content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
namespace db=veingine::ecsdb;
namespace schema=veingine::schema;
static void check(bool ok,const char *what){if(!ok){fprintf(stderr,"World save links: %s\n",what);exit(1);}}
static const v::Player *player(const v::World &w,e::EcsEntity p){
    return static_cast<const v::Player *>(e::ecs_get_const(w.ecs,p,w.player));
}
static uint64_t digest(const v::World &w){
    v::WorldSaveLink rows[16]{};uint32_t count{};size_t bytes{};
    check(v::world_save_links_collect(w,rows,16,&count)&&schema::schema_wire_size(v::world_save_link_schema,&bytes),"portable digest rows");
    auto *wire=static_cast<uint8_t *>(malloc(bytes));check(wire,"wire allocation");
    uint64_t h=UINT64_C(14695981039346656037);
    for(uint32_t i=0;i<count;++i){
        check(schema::schema_wire_encode(v::world_save_link_schema,rows+i,wire,bytes),"portable digest encode");
        for(size_t n=0;n<bytes;++n)h=(h^wire[n])*UINT64_C(1099511628211);
    }
    free(wire);return h;
}
static void same_identity(const v::World &w,const db::SnapshotEntity *expected,uint32_t n,uint64_t water){
    db::SnapshotEntity current[16]{};uint32_t count{};uint64_t issued{};
    check(v::world_identity_collect(w,current,16,&count,&issued)&&count==n&&issued==water,"unchanged identity count/watermark");
    for(uint32_t i=0;i<count;++i)check(current[i].id==expected[i].id&&current[i].entity==expected[i].entity,"unchanged identity mapping");
}
int main(){
    constexpr char source[]=R"LUA(
local costs={} for i=1,64 do costs[i]=1 end
return {version=3,prefabs={{id="hall",components={identity={name="Hall"},mesh={key="hall.mesh"},health={hp=10},footprint={width=.4,depth=.4}}}},
 map={columns=8,rows=8,cell_size=1,costs=costs,
 starts={{id="left",building="hall",x=-2.5,z=-2.5},{id="right",building="hall",x=2.5,z=2.5}},
 objects={{mesh="stone.mesh",x=0.5,z=0.5,yaw=0,scale=1,width=.4,depth=.4}}}}
)LUA";
    v::Content content{};char error[256]{};
    const v::ContentLimits limits{128,1<<20,1<<20,sizeof(source),100000};
    check(v::content_load(&content,source,sizeof(source)-1,limits,error,sizeof(error)),error);
    const v::WorldConfig cfg{{32,64,96},1<<20,1<<20};v::World original{},candidate{};
    check(v::world_create(&original,&content,cfg)&&v::world_create(&candidate,&content,cfg),"actual worlds");
    const auto source_map=v::world_map_object(original,0),target_map=v::world_map_object(candidate,0);
    e::EcsEntity a{},b{},a_hq{},b_hq{},ca{},cb{},ca_hq{},noise{};
    check(v::world_add_player(&original,0,&a)==e::ECS_OK&&v::world_add_player(&original,0,&b)==e::ECS_OK&&
          v::world_place_headquarters(&original,a,-2.5f,-2.5f,&a_hq)==v::PLACEMENT_OK&&
          v::world_place_headquarters(&original,b,2.5f,2.5f,&b_hq)==v::PLACEMENT_OK,"original real HQ");
    const auto removed=v::world_identity(original,b_hq);
    check(removed&&v::world_remove_building(&original,b_hq)&&!v::world_resolve_identity(original,removed).generation&&
          player(original,b)->headquarters_placed&&!player(original,b)->headquarters.generation&&
          v::world_check_headquarters_placement(&original,b,2.5f,2.5f)==v::PLACEMENT_ALREADY_PLACED,
          "loss preserves permanent HQ decision without dangling native sentinel");
    // Reverse the player publication order and insert non-addressed storage noise.
    // The true original stable identities must be restored against these
    // DIFFERENT handles, not copied as native ECS data.
    check(v::world_add_player(&candidate,0,&cb)==e::ECS_OK&&v::world_add_player(&candidate,0,&ca)==e::ECS_OK&&
          e::ecs_spawn(candidate.ecs,{&candidate.scene.local,1},&noise)==e::ECS_OK&&
          v::world_place_headquarters(&candidate,ca,-2.5f,-2.5f,&ca_hq)==v::PLACEMENT_OK&&
          ca!=a&&cb!=b&&ca_hq!=a_hq&&!v::world_identity(candidate,noise),"different local allocation order");
    db::SnapshotEntity captured[16]{},initial[16]{},mapping[16]{};
    uint32_t count{},initial_count{};uint64_t issued{},initial_issued{};
    check(v::world_identity_collect(original,captured,16,&count,&issued)&&count==4&&issued==removed&&issued>captured[count-1].id,
          "collect all live IDs and retired high-water mark");
    check(v::world_identity_collect(candidate,initial,16,&initial_count,&initial_issued)&&initial_count==count,"candidate preflight");
    for(uint32_t i=0;i<count;++i){
        const auto &r=captured[i];mapping[i]={r.id,r.entity==source_map?target_map:r.entity==a?ca:r.entity==b?cb:r.entity==a_hq?ca_hq:e::EcsEntity{}};
        check(mapping[i].entity.generation,"all decoded live rows mapped");
    }
    uint64_t scratch[1]{};const auto expected_initial=digest(candidate);
    auto invalid=[&]{
        same_identity(candidate,initial,initial_count,initial_issued);
        check(digest(candidate)==expected_initial,"identity failure preserves live canonical link digest");
    };
    check(!v::world_identity_restore(candidate,mapping,count-1,issued,scratch,1),"missing addressed entity rejected");invalid();
    check(!v::world_identity_restore(candidate,mapping,count,0,scratch,1),"watermark below live IDs rejected");invalid();
    check(!v::world_identity_restore(candidate,mapping,count,issued,scratch,0),"scratch budget rejected");invalid();
    auto old=mapping[1];mapping[1].id=mapping[0].id;
    check(!v::world_identity_restore(candidate,mapping,count,issued,scratch,1),"duplicate portable ID rejected");invalid();mapping[1]=old;
    mapping[1].entity=mapping[0].entity;
    check(!v::world_identity_restore(candidate,mapping,count,issued,scratch,1),"duplicate local entity rejected");invalid();mapping[1]=old;
    mapping[1].entity=noise;
    check(!v::world_identity_restore(candidate,mapping,count,issued,scratch,1),"unaddressed entity rejected");invalid();mapping[1]=old;
    check(v::world_identity_restore(candidate,mapping,count,issued,scratch,1),"candidate stable identity restored");
    same_identity(candidate,mapping,count,issued);
    check(!v::world_resolve_identity(candidate,removed).generation,"retired ID never resurrected");

    v::WorldSaveLink links[16]{},decoded[16]{};uint32_t links_count{};
    check(v::world_save_links_collect(original,links,16,&links_count)&&links_count==3,"capture complete native Owner/Player links");
    size_t wire_size{};check(schema::schema_valid(v::world_save_link_schema)&&
          schema::schema_wire_size(v::world_save_link_schema,&wire_size),"shared schema valid");
    auto *wire=static_cast<uint8_t *>(malloc(wire_size));check(wire,"wire scratch");
    uint32_t owner_row=UINT32_MAX,player_row=UINT32_MAX;
    for(uint32_t i=0;i<links_count;++i){
        check(schema::schema_wire_encode(v::world_save_link_schema,links+i,wire,wire_size)&&
              schema::schema_wire_decode(v::world_save_link_schema,wire,wire_size,decoded+i)&&
              schema::schema_value_valid(v::world_save_link_schema,decoded+i),"shared portable link codec");
        if(decoded[i].owner)owner_row=i;
        else if(decoded[i].headquarters)player_row=i;
    }
    free(wire);check(owner_row!=UINT32_MAX&&player_row!=UINT32_MAX,"locate actual links");
    // Candidate current ownership deliberately disagrees with saved graph.
    const v::Owner wrong{cb};check(e::ecs_set(candidate.ecs,ca_hq,candidate.owner,&wrong)==e::ECS_OK,"candidate unresolved placeholder");
    auto unchanged=[&]{
        check(v::world_owner(candidate,ca_hq)==cb&&player(candidate,ca)->headquarters==ca_hq&&
              !player(candidate,cb)->headquarters_placed&&!player(candidate,cb)->headquarters.generation,
              "bad link restore leaves every candidate native component untouched");
    };
    check(!v::world_save_links_restore(candidate,decoded,links_count-1),"missing link rejected");unchanged();
    auto saved=decoded[owner_row];decoded[owner_row].owner=removed;
    check(!v::world_save_links_restore(candidate,decoded,links_count),"reference to retired ID rejected");unchanged();decoded[owner_row]=saved;
    decoded[owner_row].owner=v::world_identity(original,b);
    check(!v::world_save_links_restore(candidate,decoded,links_count),"foreign HQ rejected");unchanged();decoded[owner_row]=saved;
    saved=decoded[player_row];decoded[player_row].headquarters=v::world_identity(original,b);
    check(!v::world_save_links_restore(candidate,decoded,links_count),"HQ target not a building rejected");unchanged();decoded[player_row]=saved;
    strcpy(decoded[player_row].starting_building,"missing");
    check(!v::world_save_links_restore(candidate,decoded,links_count),"unknown authored content key rejected");unchanged();decoded[player_row]=saved;
    saved=decoded[1];decoded[1].id=decoded[0].id;
    check(!v::world_save_links_restore(candidate,decoded,links_count),"duplicate link row rejected");unchanged();decoded[1]=saved;
    check(v::world_save_links_restore(candidate,decoded,links_count)&&v::world_owner(candidate,ca_hq)==ca&&
          player(candidate,ca)->headquarters==ca_hq&&player(candidate,cb)->headquarters_placed&&
          !player(candidate,cb)->headquarters.generation&&digest(candidate)==digest(original),
          "whole graph roundtrip across different handles, canonical digest identical");
    check(v::world_check_headquarters_placement(&candidate,cb,2.5f,2.5f)==v::PLACEMENT_ALREADY_PLACED,"restored loss still rejects a second HQ");
    e::EcsEntity next_a{},next_b{};
    check(v::world_add_player(&original,0,&next_a)==e::ECS_OK&&v::world_add_player(&candidate,0,&next_b)==e::ECS_OK&&
          v::world_identity(original,next_a)==issued+1&&v::world_identity(candidate,next_b)==issued+1&&
          digest(candidate)==digest(original),"continued identity issuance and links deterministic");
    // Independently restore an unpublished candidate near portable-ID
    // exhaustion. A promised future entity protects the final ID even when
    // many reusable ECS handles remain; consuming it never resurrects IDs.
    v::World exhausted{};check(v::world_create(&exhausted,&content,cfg),"exhaustion candidate");
    db::SnapshotEntity last_rows[16]{};uint32_t last_count{};uint64_t last_issued{};
    check(v::world_identity_collect(exhausted,last_rows,16,&last_count,&last_issued)&&
          v::world_identity_restore(exhausted,last_rows,last_count,UINT64_MAX-1,scratch,1)&&
          v::world_identity_reservation_room(exhausted,1),"final ID reservation admission");
    v::world_identity_reservation_add(exhausted);
    check(v::world_identity_reserved(exhausted)==1&&!v::world_identity_reservation_room(exhausted,1)&&
          !v::world_identity_prepare(exhausted,1)&&v::world_identity_prepare(exhausted,1,1),
          "ordinary spawn cannot consume promised final ID");
    e::EcsEntity final_entity{};
    check(e::ecs_spawn(exhausted.ecs,{&exhausted.network_identity,1},&final_entity)==e::ECS_OK&&
          !v::world_identity_can_publish(exhausted,&final_entity,1)&&
          v::world_identity_publish(exhausted,&final_entity,1,1),"publication consumes exact future credit");
    v::world_identity_reservation_remove(exhausted);
    check(v::world_identity(exhausted,final_entity)==UINT64_MAX&&v::world_identity_reserved(exhausted)==0&&
          e::ecs_despawn(exhausted.ecs,final_entity)==e::ECS_OK&&
          !v::world_identity_prepare(exhausted,1)&&!v::world_identity_reservation_room(exhausted,1),
          "retirement cannot reuse an issued portable ID");
    v::world_destroy(&exhausted);
    v::world_destroy(&candidate);v::world_destroy(&original);v::content_destroy(&content);
    puts("World save links: actual cross-world portable identity and HQ/Owner graph roundtrip, retired watermark and transactional validation PASS");
}
