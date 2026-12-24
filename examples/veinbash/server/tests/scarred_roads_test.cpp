#include "assets.hpp"
#include "../../tests/support/combat_fixture.hpp"
#include "simulation/anatomy.hpp"
#include "simulation/actors/navigation.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/economy/inventory_save_access.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecsdb/database.hpp"
#include "veingine/assets/binary.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;namespace s=v::server;namespace e=veingine::ecs;namespace d=veingine::ecsdb;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"%d: %s\n",__LINE__,#v);return 1;}}while(0)
namespace {
using veinbash_test::subject;using veinbash_test::order;using veinbash_test::scout;using veinbash_test::strike;using veinbash_test::reach_storage;using veinbash_test::region_condition;
// Use the shared portable schema codec for exact regional payload evidence.
bool regions(const v::World &w,e::EcsEntity actor,const char *key,uint32_t expected,uint8_t *wire,size_t capacity,uint32_t *wounded){
    const auto *binding=d::database_find(w.prefab_database,key);
    const auto *payload=binding?e::ecs_get_const(w.ecs,actor,binding->component):nullptr;
    size_t bytes{};
    if(!payload||binding->schema->property_count!=expected||!veingine::schema::schema_wire_size(*binding->schema,&bytes)||
       bytes!=capacity||!veingine::schema::schema_wire_encode(*binding->schema,payload,wire,capacity))return false;
    *wounded=0;
    for(uint32_t i=0;i<expected;++i){
        float value;memcpy(&value,static_cast<const uint8_t *>(payload)+binding->schema->properties[i].offset,sizeof(value));
        if(value<1)++*wounded;
    }
    return true;
}
bool substitute_payload(const char *source,const char *dest,const uint8_t *needle,const uint8_t *replacement,size_t width){
    // Modify only the unique shared-schema payload in a valid captured
    // envelope; retain a correct CRC without a duplicate save decoder.
    FILE *f=fopen(source,"rb");if(!f)return false;
    if(fseek(f,0,SEEK_END)){fclose(f);return false;}
    const long length=ftell(f);
    if(length<=48||size_t(length)<width||fseek(f,0,SEEK_SET)){fclose(f);return false;}
    auto *data=static_cast<uint8_t *>(malloc(size_t(length)));if(!data){fclose(f);return false;}
    const bool read=fread(data,1,size_t(length),f)==size_t(length);const bool closed=fclose(f)==0;
    size_t found=0;uint32_t count=0;
    if(read&&closed)for(size_t i=48;i<=size_t(length)-width;++i)if(!memcmp(data+i,needle,width)){found=i;++count;}
    bool ok=false;
    if(count==1){
        memcpy(data+found,replacement,width);
        veingine::assets::write_u32_le(data+36,veingine::assets::crc32c(data+48,size_t(length)-48));
        f=fopen(dest,"wbx");if(f){ok=fwrite(data,1,size_t(length),f)==size_t(length);ok=fclose(f)==0&&ok;}
    }
    free(data);return ok;
}
bool corrupt_region(const char *source,const char *dest,const uint8_t *needle,size_t width){
    auto *replacement=static_cast<uint8_t *>(malloc(width));if(!replacement||width<4){free(replacement);return false;}
    memcpy(replacement,needle,width);
    // IEEE binary32 finite 1.1, invalid normalized condition.
    veingine::assets::write_u32_le(replacement,UINT32_C(0x3f8ccccd));
    const bool ok=substitute_payload(source,dest,needle,replacement,width);free(replacement);return ok;
}
bool stale_reservation(const char *source,const char *dest,uint64_t id){
    v::InventoryCheckpointRow good{};good.subject=id;good.kind=v::save_reservation;
    strcpy(good.resource,"ashwood_right_prosthesis");strcpy(good.slot,"right_arm_support");
    auto bad=good;strcpy(bad.resource,"ashwood_right_armature");
    size_t width{};if(!veingine::schema::schema_wire_size(v::inventory_checkpoint_schema,&width)||width>SIZE_MAX/2)return false;
    auto *wire=static_cast<uint8_t *>(malloc(width*2));if(!wire)return false;
    const bool ok=veingine::schema::schema_wire_encode(v::inventory_checkpoint_schema,&good,wire,width)&&
        veingine::schema::schema_wire_encode(v::inventory_checkpoint_schema,&bad,wire+width,width)&&
        substitute_payload(source,dest,wire,wire+width,width);
    free(wire);return ok;
}
int replacement_phase(s::MatchSession &state,s::Options opts,volatile sig_atomic_t &stop,e::EcsEntity human,e::EcsEntity wolf,
                      uint32_t brace,uint32_t slot,const char *save_path){
    auto &m=*state.match;const auto owner=v::world_owner(m.world,human),enemy=v::world_owner(m.world,wolf);
    auto *stock=v::logistics_inventory(m.logistics);const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m.world.ecs,owner,m.world.player));
    CHECK(player&&player->headquarters.generation);const auto hq=player->headquarters;
    uint32_t pickaxe{},held_slot{},prosthesis{},unaffected{};uint64_t held{},reserved{};uint32_t item{};
    CHECK(v::content_find_resource(*m.world.content,"pickaxe",&pickaxe)&&v::content_find_resource(*m.world.content,"ashwood_right_prosthesis",&prosthesis)&&
        v::inventory_choose_slot(stock,human,pickaxe,&held_slot)&&v::inventory_slot_resource(stock,human,held_slot,&item)&&item==pickaxe&&
        v::inventory_quantity(stock,human,pickaxe,&held)&&held==1&&region_condition(m.world,human,"right_arm")>0&&
        !v::inventory_slot_accepts(stock,human,slot,prosthesis)&&!v::inventory_choose_slot(stock,human,prosthesis,&item)&&
        v::match_equip_slot(&m,owner,human,hq,slot,prosthesis)==v::INVENTORY_TOOL&&
        v::match_equip_slot(&m,owner,human,{},slot,brace)==v::INVENTORY_OK);
    const v::InventoryEquipmentSlot *layout{};uint32_t slots{};CHECK(v::inventory_equipment_layout(stock,human,&layout,&slots));
    uint32_t torso=UINT32_MAX;for(uint32_t i=0;i<slots;++i)if(!strcmp(layout[i].id,"torso"))torso=i;
    CHECK(torso!=UINT32_MAX&&v::inventory_slot_resource(stock,human,torso,&unaffected)&&unaffected!=v::inventory_no_item);
    const auto all=[](void *,uint32_t){return true;};
    CHECK(v::inventory_release_matching_slots(stock,enemy,human,all,nullptr)==v::INVENTORY_OWNER&&
        v::inventory_slot_resource(stock,human,slot,&item)&&item==brace&&v::inventory_slot_resource(stock,human,held_slot,&item)&&item==pickaxe);
    // Actual wolf attacks cross the authored loss threshold; the held tool
    // and brace must be released together while all finite items stay carried.
    for(uint32_t i=0;i<24&&region_condition(m.world,human,"right_arm")>0;++i)
        CHECK(strike(m,wolf,human,true,false)&&v::world_alive(m.world,human));
    CHECK(region_condition(m.world,human,"right_arm")==0&&v::anatomy_entity_valid(m.world,human)&&
        v::inventory_slot_resource(stock,human,slot,&item)&&item==v::inventory_no_item&&
        v::inventory_slot_resource(stock,human,held_slot,&item)&&item==v::inventory_no_item&&
        v::inventory_quantity(stock,human,pickaxe,&held)&&held==1&&
        v::inventory_equipped_quantity(stock,human,pickaxe,&reserved)&&reserved==0&&!v::inventory_has_equipped(stock,human,pickaxe)&&
        v::inventory_quantity(stock,human,brace,&held)&&held==1&&v::inventory_equipped_quantity(stock,human,brace,&reserved)&&reserved==0&&
        !v::inventory_slot_accepts(stock,human,slot,brace)&&!v::inventory_slot_accepts(stock,human,held_slot,pickaxe)&&
        !v::inventory_choose_slot(stock,human,pickaxe,&item)&&
        v::inventory_equip_slot(stock,owner,human,held_slot,pickaxe)==v::INVENTORY_TOOL&&
        v::match_equip_slot(&m,owner,human,{},slot,brace)==v::INVENTORY_TOOL&&
        v::inventory_slot_resource(stock,human,torso,&item)&&item==unaffected&&v::inventory_slot_accepts(stock,human,torso,unaffected)&&
        v::inventory_slot_accepts(stock,human,slot,prosthesis)&&!v::inventory_slot_accepts(stock,human,held_slot,prosthesis)&&
        v::inventory_integrity(stock));
    const double lost=v::anatomy_attack_scale(m.world,human);const float hp=v::world_health(m.world,human);
    printf("Actual lost right arm: condition0, vitality %.3f, tool+brace removed to carried stock, torso unchanged; outgoing factor %.5f.\n",double(hp),lost);
    CHECK(reach_storage(m,human,hq)&&v::inventory_quantity(stock,hq,prosthesis,&held)&&!held&&
        v::match_equip_slot(&m,owner,human,hq,slot,prosthesis)==v::INVENTORY_INSUFFICIENT&&
        v::match_equip_slot(&m,enemy,human,hq,slot,prosthesis)==v::INVENTORY_OWNER&&
        v::match_equip_slot(&m,enemy,wolf,hq,slot,prosthesis)!=v::INVENTORY_OK);
    uint32_t recipe=UINT32_MAX;for(uint32_t i=0;i<m.economy.recipe_count;++i){const auto &r=m.economy.recipes[i];
        if(r.output_count==1&&r.outputs[0].resource==prosthesis)recipe=i;}
    CHECK(recipe!=UINT32_MAX);const auto &r=m.economy.recipes[recipe];CHECK(r.input_count==2);
    uint64_t before[2]{};
    for(uint32_t i=0;i<r.input_count;++i)CHECK(v::inventory_quantity(stock,hq,r.inputs[i].resource,before+i)&&before[i]>=r.inputs[i].quantity);
    CHECK(v::match_recipe_start(&m,owner,hq,recipe)==v::LOGISTICS_OK);
    for(uint64_t t=0;t<r.duration_ns/m.step_ns+2;++t)CHECK(v::match_tick(&m));
    for(uint32_t i=0;i<r.input_count;++i)CHECK(v::inventory_quantity(stock,hq,r.inputs[i].resource,&held)&&held==before[i]-r.inputs[i].quantity);
    CHECK(v::inventory_quantity(stock,hq,prosthesis,&held)&&held==1&&
        v::match_equip_slot(&m,owner,human,hq,slot,prosthesis)==v::INVENTORY_OK&&
        v::inventory_quantity(stock,hq,prosthesis,&held)&&!held&&
        v::inventory_quantity(stock,human,prosthesis,&held)&&held==1&&
        v::inventory_equipped_quantity(stock,human,prosthesis,&reserved)&&reserved==1&&
        region_condition(m.world,human,"right_arm")==0&&v::world_health(m.world,human)==hp&&
        !v::inventory_slot_accepts(stock,human,held_slot,pickaxe)&&!v::inventory_slot_accepts(stock,human,slot,brace));
    const double replaced=v::anatomy_attack_scale(m.world,human);CHECK(replaced>lost&&replaced<=1);
    uint8_t biological[6*sizeof(float)],restored_body[sizeof(biological)];uint32_t wounds{};
    CHECK(regions(m.world,human,"scarred.human",6,biological,sizeof(biological),&wounds));
    printf("Actual replacement: finite recipe/owned transfer, region stays0, outgoing %.5f -> %.5f, vitality unchanged %.3f.\n",lost,replaced,double(hp));
    CHECK(scout(m,human,wolf)&&strike(m,human,wolf,replaced<1,false)&&v::inventory_integrity(stock));
    const auto id=v::world_identity(m.world,human),tick=m.tick,fingerprint=state.authority_fingerprint;
    char path[1024]{},stale[1024]{};const int n=snprintf(path,sizeof(path),"%s.replacement",save_path),z=snprintf(stale,sizeof(stale),"%s.stale",save_path);
    CHECK(n>0&&size_t(n)<sizeof(path)&&z>0&&size_t(z)<sizeof(stale));
    opts.save_on_stop=path;opts.load_save=nullptr;CHECK(s::session_save(state,opts)==v::MATCH_SAVE_OK);s::session_close(&state);
    CHECK(stale_reservation(path,stale,id));opts.save_on_stop=nullptr;opts.load_save=stale;
    CHECK(!s::session_open(&state,opts,&stop)&&!state.match);s::session_close(&state);
    opts.load_save=path;CHECK(s::session_open(&state,opts,&stop)&&state.authority_fingerprint==fingerprint&&state.match->tick==tick);
    auto &rebuilt=*state.match;const auto actor=v::world_resolve_identity(rebuilt.world,id);stock=v::logistics_inventory(rebuilt.logistics);
    CHECK(actor.generation&&region_condition(rebuilt.world,actor,"right_arm")==0&&
        regions(rebuilt.world,actor,"scarred.human",6,restored_body,sizeof(restored_body),&wounds)&&!memcmp(biological,restored_body,sizeof(biological))&&
        v::anatomy_attack_scale(rebuilt.world,actor)==replaced&&
        v::inventory_slot_resource(stock,actor,slot,&item)&&item==prosthesis&&v::inventory_equipped_quantity(stock,actor,prosthesis,&reserved)&&reserved==1&&
        v::match_unequip_slot(&rebuilt,v::world_owner(rebuilt.world,actor),actor,slot)==v::INVENTORY_OK&&
        v::anatomy_attack_scale(rebuilt.world,actor)==lost&&region_condition(rebuilt.world,actor,"right_arm")==0&&
        !v::inventory_slot_accepts(stock,actor,held_slot,pickaxe)&&!v::inventory_slot_accepts(stock,actor,slot,brace)&&
        v::inventory_quantity(stock,actor,prosthesis,&held)&&held==1&&
        v::match_equip_slot(&rebuilt,v::world_owner(rebuilt.world,actor),actor,{},slot,prosthesis)==v::INVENTORY_OK&&
        v::anatomy_attack_scale(rebuilt.world,actor)==replaced&&v::inventory_integrity(stock));
    s::session_close(&state);
    puts("Scarred loss/replacement: actual combat cut, atomic gear release/no item loss, finite craft+owned transfer, ordinary/brace/missing/foreign/wolf rejected, restored attack, valid-CRC stale reservation rejected, exact saved missing region and replacement PASS");
    return 0;
}
int support_phase(const char *root,const char *save_path){
    s::Options opts{};opts.root=root;opts.catalog="session_catalog.lua";opts.map="reach_of_the_fallen";
    const char *selected[]{"scarred_roads"};opts.mods=selected;opts.mod_count=1;
    volatile sig_atomic_t stop{};s::MatchSession state{};CHECK(s::session_open(&state,opts,&stop));
    auto &m=*state.match;const auto human=subject(m,"roadwarden",0),wolf=subject(m,"ash_wolf",1);
    const auto owner=v::world_owner(m.world,human),enemy=v::world_owner(m.world,wolf);
    auto *stock=v::logistics_inventory(m.logistics);
    CHECK(human.generation&&wolf.generation&&owner.generation&&enemy.generation&&v::anatomy_attack_scale(m.world,human)==1);
    const char *items[]{"ashwood_left_armature","ashwood_right_armature"},*fields[]{"left_arm","right_arm"};
    uint32_t resource[2]{},slot[2]{},recipe[2]{UINT32_MAX,UINT32_MAX};
    for(uint32_t i=0;i<2;++i){
        CHECK(v::content_find_resource(*m.world.content,items[i],resource+i)&&v::inventory_choose_slot(stock,human,resource[i],slot+i));
        for(uint32_t j=0;j<m.economy.recipe_count;++j){
            const auto &r=m.economy.recipes[j];if(r.output_count==1&&r.outputs[0].resource==resource[i])recipe[i]=j;
        }
        CHECK(recipe[i]!=UINT32_MAX);
    }
    CHECK(slot[0]!=slot[1]&&!v::inventory_slot_accepts(stock,human,slot[0],resource[1])&&
        !v::inventory_has_container(stock,wolf));
    const auto *start=m.players[0].start;e::EcsEntity hq{};
    CHECK(v::match_place_headquarters(&m,owner,start->x,start->z,&hq)==v::PLACEMENT_OK);
    uint64_t quantity{};CHECK(v::inventory_quantity(stock,hq,resource[0],&quantity)&&!quantity);
    // Both authored recipes require finite material. Accumulate their common
    // input quantities from actual resolved definitions, no inventory grants.
    const auto &r0=m.economy.recipes[recipe[0]],&r1=m.economy.recipes[recipe[1]];
    CHECK(r0.input_count==r1.input_count&&r0.input_count);
    for(uint32_t i=0;i<r0.input_count;++i){
        CHECK(r0.inputs[i].resource==r1.inputs[i].resource&&r0.inputs[i].quantity<=UINT64_MAX-r1.inputs[i].quantity);
        e::EcsEntity worker{};CHECK(veinbash_test::collect(m,owner,hq,{r0.inputs[i].resource,r0.inputs[i].quantity+r1.inputs[i].quantity},&worker)&&
            veinbash_test::clear_access(m,owner,hq,worker));
    }
    CHECK(reach_storage(m,human,hq)&&
        v::match_equip_slot(&m,owner,human,hq,slot[0],resource[0])==v::INVENTORY_INSUFFICIENT&&
        v::match_equip_slot(&m,enemy,human,hq,slot[0],resource[0])==v::INVENTORY_OWNER&&
        v::match_equip_slot(&m,owner,human,hq,slot[0],resource[1])==v::INVENTORY_TOOL&&
        v::match_equip_slot(&m,enemy,wolf,hq,slot[0],resource[0])!=v::INVENTORY_OK);
    for(uint32_t i=0;i<2;++i){
        const auto &r=m.economy.recipes[recipe[i]];CHECK(v::match_recipe_start(&m,owner,hq,recipe[i])==v::LOGISTICS_OK);
        for(uint64_t t=0;t<r.duration_ns/m.step_ns+2;++t)CHECK(v::match_tick(&m));
        CHECK(v::inventory_quantity(stock,hq,resource[i],&quantity)&&quantity==1);
    }
    for(uint32_t i=0;i<2;++i){
        uint64_t held{},reserved{};CHECK(v::match_equip_slot(&m,owner,human,hq,slot[i],resource[i])==v::INVENTORY_OK&&
            v::inventory_quantity(stock,hq,resource[i],&quantity)&&quantity==0&&
            v::inventory_quantity(stock,human,resource[i],&held)&&held==1&&
            v::inventory_equipped_quantity(stock,human,resource[i],&reserved)&&reserved==1&&v::anatomy_attack_scale(m.world,human)==1&&
            v::match_unequip_slot(&m,owner,human,slot[i])==v::INVENTORY_OK&&
            v::inventory_equipped_quantity(stock,human,resource[i],&reserved)&&reserved==0);
    }
    CHECK(v::inventory_integrity(stock)&&scout(m,human,wolf)&&strike(m,human,wolf,false));
    // Real hostile attacks, not a manually authored injury. Stop on the first
    // actually wounded supported arm; retained items are carried unreserved.
    uint32_t wounded=UINT32_MAX;
    for(uint32_t t=0;t<12&&wounded==UINT32_MAX;++t){
        CHECK(strike(m,wolf,human,true,false)&&v::world_alive(m.world,human));
        for(uint32_t i=0;i<2;++i)if(region_condition(m.world,human,fields[i])<.85f){wounded=i;break;}
    }
    CHECK(wounded!=UINT32_MAX);
    const double biological=v::anatomy_attack_scale(m.world,human);const float local=region_condition(m.world,human,fields[wounded]),vitality=v::world_health(m.world,human);
    uint8_t before[6*sizeof(float)],after[sizeof(before)];uint32_t count{};
    CHECK(regions(m.world,human,"scarred.human",6,before,sizeof(before),&count)&&count&&
        v::match_equip_slot(&m,owner,human,{},slot[wounded],resource[wounded])==v::INVENTORY_OK);
    const double supported=v::anatomy_attack_scale(m.world,human);
    uint64_t held{},reserved{};
    CHECK(supported>biological&&supported<=1&&v::world_health(m.world,human)==vitality&&
        region_condition(m.world,human,fields[wounded])==local&&
        regions(m.world,human,"scarred.human",6,after,sizeof(after),&count)&&!memcmp(before,after,sizeof(before))&&
        v::inventory_quantity(stock,human,resource[wounded],&held)&&held==1&&
        v::inventory_equipped_quantity(stock,human,resource[wounded],&reserved)&&reserved==1&&
        v::match_unequip_slot(&m,owner,human,slot[wounded])==v::INVENTORY_OK&&v::anatomy_attack_scale(m.world,human)==biological&&
        v::match_equip_slot(&m,owner,human,{},slot[wounded],resource[wounded])==v::INVENTORY_OK&&v::anatomy_attack_scale(m.world,human)==supported);
    printf("Physical %s: biological region %.5f, effective outgoing factor %.5f -> %.5f; vitality unchanged %.3f; one real reserved item.\n",
        items[wounded],local,biological,supported,double(vitality));
    CHECK(strike(m,human,wolf,supported<1,false)&&v::inventory_integrity(stock));
    const auto human_id=v::world_identity(m.world,human),wolf_id=v::world_identity(m.world,wolf),tick=m.tick,fingerprint=state.authority_fingerprint;
    opts.save_on_stop=save_path;CHECK(s::session_save(state,opts)==v::MATCH_SAVE_OK);s::session_close(&state);
    opts.save_on_stop=nullptr;opts.load_save=save_path;
    CHECK(s::session_open(&state,opts,&stop)&&state.authority_fingerprint==fingerprint&&state.match->tick==tick);
    auto &restored=*state.match;const auto actor=v::world_resolve_identity(restored.world,human_id);stock=v::logistics_inventory(restored.logistics);
    uint32_t item{};CHECK(actor.generation&&v::anatomy_attack_scale(restored.world,actor)==supported&&
        v::inventory_slot_resource(stock,actor,slot[wounded],&item)&&item==resource[wounded]&&
        v::inventory_quantity(stock,actor,item,&held)&&held==1&&v::inventory_equipped_quantity(stock,actor,item,&reserved)&&reserved==1&&
        regions(restored.world,actor,"scarred.human",6,after,sizeof(after),&count)&&!memcmp(before,after,sizeof(before))&&
        v::match_unequip_slot(&restored,v::world_owner(restored.world,actor),actor,slot[wounded])==v::INVENTORY_OK&&
        v::anatomy_attack_scale(restored.world,actor)==biological&&v::inventory_quantity(stock,actor,item,&held)&&held==1&&
        v::inventory_equipped_quantity(stock,actor,item,&reserved)&&reserved==0&&v::inventory_integrity(stock));
    puts("Scarred support: finite harvested/crafted armatures, actual owned transfer, missing/foreign/incompatible/wolf rejected, effective combat support, removal and exact saved reservation PASS");
    const auto enemy_actor=v::world_resolve_identity(restored.world,wolf_id);
    CHECK(enemy_actor.generation&&replacement_phase(state,opts,stop,actor,enemy_actor,resource[1],slot[1],save_path)==0);
    return 0;
}
// Boundary fixture calls the same regional impact kernel directly, not extra
// full combat encounters. The preceding tests exercise real hostile strikes.
int multi_region_phase(const char *root,const char *save_path){
    s::Options opts{};opts.root=root;opts.catalog="session_catalog.lua";opts.map="reach_of_the_fallen";
    const char *selected[]{"scarred_roads"};opts.mods=selected;opts.mod_count=1;
    volatile sig_atomic_t stop{};s::MatchSession state{};CHECK(s::session_open(&state,opts,&stop));
    auto &m=*state.match;const auto first=subject(m,"roadwarden",0),second=subject(m,"salvager",0),wolf=subject(m,"ash_wolf",1);
    const auto owner=v::world_owner(m.world,first);auto *stock=v::logistics_inventory(m.logistics);
    CHECK(first.generation&&second.generation&&wolf.generation&&owner.generation&&v::world_owner(m.world,second)==owner);
    uint32_t replacement{},recipe=UINT32_MAX;
    CHECK(v::content_find_resource(*m.world.content,"ashwood_left_prosthesis",&replacement));
    for(uint32_t i=0;i<m.economy.recipe_count;++i){
        const auto &r=m.economy.recipes[i];if(r.output_count==1&&r.outputs[0].resource==replacement)recipe=i;
    }
    CHECK(recipe!=UINT32_MAX);const auto &r=m.economy.recipes[recipe];const auto *start=m.players[0].start;e::EcsEntity hq{};
    CHECK(v::match_place_headquarters(&m,owner,start->x,start->z,&hq)==v::PLACEMENT_OK);
    for(uint32_t i=0;i<r.input_count;++i){
        e::EcsEntity worker{};CHECK(veinbash_test::collect(m,owner,hq,r.inputs[i],&worker)&&veinbash_test::clear_access(m,owner,hq,worker));
    }
    uint64_t quantity{};CHECK(v::inventory_quantity(stock,hq,replacement,&quantity)&&!quantity&&
          v::match_recipe_start(&m,owner,hq,recipe)==v::LOGISTICS_OK);
    for(uint64_t t=0;t<r.duration_ns/m.step_ns+2;++t)CHECK(v::match_tick(&m));
    CHECK(v::inventory_quantity(stock,hq,replacement,&quantity)&&quantity==1&&reach_storage(m,first,hq));
    const e::EcsEntity subjects[]{first,second};uint64_t ids[2]{};uint32_t boots[2]{},feet[2]{UINT32_MAX,UINT32_MAX};
    uint8_t before[2][6*sizeof(float)]{};uint32_t wounds{};
    const auto source=v::world_identity(m.world,wolf);
    for(uint32_t i=0;i<2;++i){
        const auto actor=subjects[i];ids[i]=v::world_identity(m.world,actor);
        const auto vitality=v::world_health(m.world,actor);
        const v::InventoryEquipmentSlot *layout{};uint32_t count{};
        CHECK(ids[i]&&v::inventory_equipment_layout(stock,actor,&layout,&count));
        for(uint32_t j=0;j<count;++j)if(!strcmp(layout[j].id,"feet"))feet[i]=j;
        uint64_t reserved{};
        CHECK(feet[i]!=UINT32_MAX&&v::inventory_slot_resource(stock,actor,feet[i],boots+i)&&boots[i]!=v::inventory_no_item&&
              v::inventory_equipped_quantity(stock,actor,boots[i],&reserved)&&reserved==1);
        for(uint64_t t=1;t<=512;++t){
            if(region_condition(m.world,actor,"left_arm")==0&&
               (region_condition(m.world,actor,"left_leg")==0||region_condition(m.world,actor,"right_leg")==0))break;
            CHECK(v::anatomy_impact(m.world,actor,8,source,ids[i],t));
        }
        CHECK(region_condition(m.world,actor,"left_arm")==0&&
              (region_condition(m.world,actor,"left_leg")==0||region_condition(m.world,actor,"right_leg")==0)&&
              v::world_health(m.world,actor)==vitality&&v::anatomy_entity_valid(m.world,actor)&&
              v::inventory_slot_resource(stock,actor,feet[i],&count)&&count==boots[i]&&v::inventory_integrity(stock)&&
              regions(m.world,actor,"scarred.human",6,before[i],sizeof(before[i]),&wounds));
        printf("Native regional-impact boundary %s: left arm lost; legs %.5f/%.5f; one real pair of boots retained.\n",
            v::prefab_name(*v::world_prefab(m.world,actor)),
            double(region_condition(m.world,actor,"left_leg")),double(region_condition(m.world,actor,"right_leg")));
    }
    uint32_t slot{};CHECK(v::inventory_choose_slot(stock,first,replacement,&slot)&&
        v::match_equip_slot(&m,owner,first,hq,slot,replacement)==v::INVENTORY_OK&&
        v::inventory_quantity(stock,hq,replacement,&quantity)&&!quantity&&
        v::inventory_equipped_quantity(stock,first,replacement,&quantity)&&quantity==1&&v::inventory_integrity(stock));
    opts.save_on_stop=save_path;CHECK(s::session_save(state,opts)==v::MATCH_SAVE_OK);s::session_close(&state);
    opts.save_on_stop=nullptr;opts.load_save=save_path;CHECK(s::session_open(&state,opts,&stop));
    auto &loaded=*state.match;stock=v::logistics_inventory(loaded.logistics);
    for(uint32_t i=0;i<2;++i){
        const auto actor=v::world_resolve_identity(loaded.world,ids[i]);uint8_t after[sizeof(before[i])]{};uint32_t item{};
        CHECK(actor.generation&&regions(loaded.world,actor,"scarred.human",6,after,sizeof(after),&wounds)&&
              !memcmp(before[i],after,sizeof(after))&&v::inventory_slot_resource(stock,actor,feet[i],&item)&&item==boots[i]);
        if(!i)CHECK(v::inventory_slot_resource(stock,actor,slot,&item)&&item==replacement&&
                    v::inventory_equipped_quantity(stock,actor,replacement,&quantity)&&quantity==1);
    }
    CHECK(v::inventory_integrity(stock));s::session_close(&state);
    puts("Scarred multi-region boundary: both human rigs, actual regional impact and finite left replacement, boot ownership, exact MatchSave reload PASS");
    return 0;
}

}
int main(int argc,char **argv){
    CHECK(argc==4);
    s::Options opts{};opts.root=argv[1];opts.catalog="session_catalog.lua";opts.map="reach_of_the_fallen";
    volatile sig_atomic_t stop{};s::MatchSession state{};CHECK(s::session_open(&state,opts,&stop)&&!state.match->world.anatomy);
    s::session_close(&state);
    const char *selected[]{"scarred_roads"};opts.mods=selected;opts.mod_count=1;
    CHECK(s::session_open(&state,opts,&stop)&&state.resolved_mods==1&&state.match->world.anatomy);
    auto &m=*state.match;const auto human=subject(m,"roadwarden",0),wolf=subject(m,"ash_wolf",1);
    CHECK(human.generation&&wolf.generation&&v::anatomy_attack_scale(m.world,human)==1&&v::anatomy_attack_scale(m.world,wolf)==1&&
        v::anatomy_entity_valid(m.world,human)&&v::anatomy_entity_valid(m.world,wolf));
    CHECK(scout(m,human,wolf)&&strike(m,human,wolf,false)&&strike(m,wolf,human,true));
    const auto human_id=v::world_identity(m.world,human),wolf_id=v::world_identity(m.world,wolf),tick=m.tick,fingerprint=state.authority_fingerprint;
    const auto human_factor=v::anatomy_attack_scale(m.world,human),wolf_factor=v::anatomy_attack_scale(m.world,wolf);
    CHECK(human_factor>0&&human_factor<1&&wolf_factor>0&&wolf_factor<1&&human_id&&wolf_id);
    uint8_t human_wire[6*sizeof(float)],wolf_wire[7*sizeof(float)];uint32_t wounds{};
    CHECK(regions(m.world,human,"scarred.human",6,human_wire,sizeof(human_wire),&wounds)&&wounds==1&&
        regions(m.world,wolf,"scarred.canid",7,wolf_wire,sizeof(wolf_wire),&wounds)&&wounds==1);
    printf("Regional ECS payload: human %zu bytes/6 independent regions, canid %zu bytes/7 independent regions; exactly one wounded region each.\n",sizeof(human_wire),sizeof(wolf_wire));
    // Negative invariant test only: invalid external reflected state cannot
    // be published as a save; restore the actual combat-created state first.
    const auto *binding=d::database_find(m.world.prefab_database,"scarred.human");CHECK(binding&&binding->schema->property_count==6);
    auto *payload=e::ecs_get(m.world.ecs,human,binding->component);CHECK(payload);
    const float vitality=v::world_health(m.world,human);
    // Edge-case fixture: complete local loss is distinct from vitality and
    // must disable the actual command, not only change a displayed number.
    for(uint32_t i=0;i<binding->schema->property_count;++i)CHECK(veingine::schema::property_number(binding->schema->properties[i],payload,0));
    CHECK(v::anatomy_attack_scale(m.world,human)==0&&v::world_health(m.world,human)==vitality&&
        !v::match_order_can_issue(&m,v::world_owner(m.world,human),human,{v::ORDER_ATTACK,{},wolf})&&
        v::combat_assign(m.combat,v::world_owner(m.world,human),human,wolf)==v::COMBAT_NO_ATTACK);
    CHECK(veingine::schema::schema_wire_decode(*binding->schema,human_wire,sizeof(human_wire),payload));
    const auto &field=binding->schema->properties[0];float old{};
    memcpy(&old,static_cast<uint8_t *>(payload)+field.offset,sizeof(old));
    CHECK(veingine::schema::property_number(field,payload,1.1)&&!v::anatomy_entity_valid(m.world,human));
    opts.save_on_stop=argv[3];CHECK(s::session_save(state,opts)!=v::MATCH_SAVE_OK);
    memcpy(static_cast<uint8_t *>(payload)+field.offset,&old,sizeof(old));
    opts.save_on_stop=argv[2];CHECK(s::session_save(state,opts)==v::MATCH_SAVE_OK);s::session_close(&state);
    CHECK(corrupt_region(argv[2],argv[3],human_wire,sizeof(human_wire)));
    opts.save_on_stop=nullptr;opts.load_save=argv[3];
    CHECK(!s::session_open(&state,opts,&stop)&&!state.match);s::session_close(&state);
    opts.load_save=argv[2];
    CHECK(s::session_open(&state,opts,&stop)&&state.authority_fingerprint==fingerprint&&state.match->tick==tick);
    const auto restored_h=v::world_resolve_identity(state.match->world,human_id),restored_w=v::world_resolve_identity(state.match->world,wolf_id);
    uint8_t restored_h_wire[sizeof(human_wire)],restored_w_wire[sizeof(wolf_wire)];
    CHECK(restored_h.generation&&restored_w.generation&&v::anatomy_attack_scale(state.match->world,restored_h)==human_factor&&
        v::anatomy_attack_scale(state.match->world,restored_w)==wolf_factor&&
        regions(state.match->world,restored_h,"scarred.human",6,restored_h_wire,sizeof(restored_h_wire),&wounds)&&wounds==1&&
        regions(state.match->world,restored_w,"scarred.canid",7,restored_w_wire,sizeof(restored_w_wire),&wounds)&&wounds==1&&
        !memcmp(human_wire,restored_h_wire,sizeof(human_wire))&&!memcmp(wolf_wire,restored_w_wire,sizeof(wolf_wire))&&
        strike(*state.match,restored_h,restored_w,true));
    s::session_close(&state);
    puts("Scarred Roads: actual human and canid impacts, region-dependent outgoing damage, invalid-state capture and valid-CRC corrupt restore rejection, exact MatchSave reload PASS");
    char support_path[1024]{};const int n=snprintf(support_path,sizeof(support_path),"%s.support",argv[2]);
    CHECK(n>0&&size_t(n)<sizeof(support_path)&&support_phase(argv[1],support_path)==0);
    char multi_path[1024]{};const int k=snprintf(multi_path,sizeof(multi_path),"%s.regions",argv[2]);
    CHECK(k>0&&size_t(k)<sizeof(multi_path)&&multi_region_phase(argv[1],multi_path)==0);
}
