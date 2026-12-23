#include "asset_wait.hpp"
#include "content/match_config.hpp"
#include "simulation/economy/logistics.hpp"
#include "simulation/economy/construction.hpp"
#include "simulation/economy/recruitment.hpp"
#include "simulation/actors/navigation.hpp"
#include <math.h>
#include "veingine/ecs/component.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace e=veingine::ecs;
namespace s=veingine::scene;
// A test chooses a real bootstrap item used by an authored harvest
// source; equipment remains in the explicit layout and actual runtime slot.
static uint32_t starter_tool(const v::EconomyDefinitions &economy,uint32_t actor){
    const auto &layout=*economy.actors[actor];
    for(uint32_t i=0;i<layout.slot_count;++i){
        const auto item=layout.slots[i].initial;
        if(item==v::inventory_no_item)continue;
        for(uint32_t j=0;j<economy.deposit_count;++j)if(economy.deposits[j].required_tool==item)return item;
    }
    return v::inventory_no_item;
}
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Shipped gameplay: %s\n",label);exit(1);}
}
static a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key){
    a::AssetHandle h{};a::AssetInfo info{};
    check(a::asset_request(server,type,key,0,&h)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,h,&info,5000)&&info.state==a::ASSET_READY,key);
    return h;
}
int main(int argc,char **argv){
    check(argc==2,"asset root");
    const v::ContentLimits limits{4096,16*1024*1024,16*1024*1024,1024*1024,8000000};
    auto *server=a::asset_server_create({argv[1],5,3,2,1,1024,16*1024*1024,32*1024*1024,4096});
    a::AssetTypeId ct{},vt{},et{};
    check(server&&a::asset_register(server,v::content_asset_loader(&limits),&ct)==a::ASSET_OK&&
          a::asset_register(server,v::match_config_loader(),&vt)==a::ASSET_OK&&
          a::asset_register(server,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK,"loaders");
    const auto ch=request(server,ct,"veinbash.lua"),vh=request(server,vt,"match.lua"),eh=request(server,et,"economy.lua");
    const auto *c=static_cast<const v::Content *>(a::asset_get(server,ch,ct));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(server,vh,vt));
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(server,eh,et));
    v::EconomyDefinitions economy{};char error[256]{};
    check(c&&cfg&&raw&&v::economy_resolve(*raw,*c,&economy,16*1024*1024,error,sizeof(error)),"resolved authored content");
    check(c->terrain.bridge_count>0&&cfg->player_count>0&&cfg->spawn_count>0,"crossing and deployment");
    uint32_t local_player=UINT32_MAX;
    for(uint32_t i=0;i<cfg->player_count;++i)if(!cfg->players[i].place_at_start){local_player=i;break;}
    check(local_player!=UINT32_MAX,"authored manual HQ player");
    v::World world{};
    const uint64_t capacity=uint64_t(c->object_count)+cfg->actors.max_actors+uint64_t(cfg->construction_limit)+cfg->player_count*2ULL+economy.deposit_count+4;
    check(capacity<=UINT32_MAX&&v::world_create(&world,c,{{uint32_t(capacity),32,48},cfg->world.terrain_bytes}),"actual world");
    auto *actors=v::actors_create(&world,cfg->actors);
    auto *log=actors?v::logistics_create(&world,actors,&economy,cfg->inventory):nullptr;
    check(actors&&log,"actual logistics runtime");
    auto *construction=v::construction_create(&world,actors,log,&economy,cfg->construction_limit);
    auto *training=v::recruitment_create(&world,actors,log,&economy);
    check(construction&&training,"actual construction and training runtime");
    auto *players=static_cast<e::EcsEntity *>(calloc(cfg->player_count,sizeof(e::EcsEntity)));
    auto *hq=static_cast<e::EcsEntity *>(calloc(cfg->player_count,sizeof(e::EcsEntity)));
    auto *spawns=static_cast<v::ActorSpawn *>(calloc(cfg->spawn_count,sizeof(v::ActorSpawn)));
    auto *units=static_cast<e::EcsEntity *>(calloc(cfg->spawn_count,sizeof(e::EcsEntity)));
    check(players&&hq&&spawns&&units,"bounded deployment");
    for(uint32_t i=0;i<cfg->player_count;++i){
        uint32_t si{};check(v::content_find_start(*c,cfg->players[i].start,&si),"start");
        const auto &start=c->starts[si];
        check(v::world_add_player(&world,start.building,&players[i])==e::ECS_OK&&
              v::logistics_storage_placement_clear(log,start.building,start.x,start.z)&&
              v::world_place_headquarters(&world,players[i],start.x,start.z,&hq[i])==v::PLACEMENT_OK&&
              v::logistics_register_building(log,hq[i])==v::INVENTORY_OK,"actual HQ/access");
    }
    for(uint32_t i=0;i<cfg->spawn_count;++i){
        const auto &sp=cfg->spawns[i];uint32_t definition{};
        check(sp.player<cfg->player_count&&v::content_find_actor(*c,sp.prefab,&definition),"spawn definition");
        spawns[i]={players[sp.player],definition,sp.x,sp.z,sp.body_scale,sp.appearance_seed};
    }
    check(v::actors_spawn(actors,spawns,cfg->spawn_count,units)==v::ACTORS_OK,"actual deployment");
    for(uint32_t i=0;i<cfg->spawn_count;++i)check(v::logistics_register_actor(log,units[i])==v::INVENTORY_OK,"unit inventory");
    v::logistics_finish_bootstrap(log);
    const auto &bridge=c->terrain.bridges[0];float x0{},z0{},x1{},z1{};
    check(v::terrain_bridge_rect(c->terrain,bridge,&x0,&z0,&x1,&z1),"deck rect");
    auto *stock=v::logistics_inventory(log);
    uint32_t chosen=UINT32_MAX,deposit=UINT32_MAX;
    uint64_t shortest=UINT64_MAX;
    // The scenario now contains many harvest sources. Choose a real
    // reachable far-bank source by a shared static route field rooted at
    // each eligible worker, rather than assuming authored list order.
    auto *probe=v::flow_create(v::map_cell_count(world.map),cfg->actors.max_flow_bytes);
    check(probe!=nullptr,"far-bank reachability field");
    const double cell_size=v::map_cell_size(world.map);
    const uint32_t columns=v::map_columns(world.map),rows=v::map_rows(world.map);
    for(uint32_t i=0;i<cfg->spawn_count;++i){
        if(cfg->spawns[i].player!=local_player)continue;
        uint32_t current{};
        v::ActorView body_data{};const auto *body=v::world_actor_view(world,units[i],&body_data);
        if(!body||!v::map_world_to_cell(world.map,spawns[i].x,spawns[i].z,&current)||
           !v::flow_build(probe,world.map,current,v::actor_collision_radius(world,units[i])))continue;
        for(uint32_t j=0;j<economy.deposit_count;++j){
            const auto &d=economy.deposits[j];
            const bool opposite=bridge.along_x?
                (spawns[i].x<x0&&d.x-d.interact_range>x1)||(spawns[i].x>x1&&d.x+d.interact_range<x0):
                (spawns[i].z<z0&&d.z-d.interact_range>z1)||(spawns[i].z>z1&&d.z+d.interact_range<z0);
            if(d.required_tool==v::inventory_no_tool||!v::inventory_has_equipped(stock,units[i],d.required_tool)||!opposite)continue;
            const double cx=double(d.x)/cell_size+columns*.5,cz=double(d.z)/cell_size+rows*.5;
            const double extent=d.interact_range/cell_size;
            const uint32_t min_x=uint32_t(fmax(0.,floor(cx-extent))),max_x=uint32_t(fmin(columns-1.,floor(cx+extent)));
            const uint32_t min_z=uint32_t(fmax(0.,floor(cz-extent))),max_z=uint32_t(fmin(rows-1.,floor(cz+extent)));
            for(uint32_t z=min_z;z<=max_z;++z)for(uint32_t x=min_x;x<=max_x;++x){
                const uint32_t cell=x+z*columns;float px{},pz{};uint32_t next{};uint64_t cost{};
                if(!v::map_cell_center(world.map,cell,&px,&pz)||hypot(double(px)-d.x,double(pz)-d.z)>d.interact_range)continue;
                const auto reachable=v::flow_next(probe,world.map,cell,&next,&cost);
                if((reachable==v::FlowStatus::step||reachable==v::FlowStatus::reached)&&cost<shortest){
                    shortest=cost;chosen=i;deposit=j;
                }
            }
        }
    }
    v::flow_destroy(probe);
    check(chosen!=UINT32_MAX,"authored local worker with compatible tool and far-bank deposit");
    const auto worker=units[chosen],owner=players[local_player],storage=hq[local_player];
    const auto res=economy.deposits[deposit].resource;
    uint64_t before{},quantity{};
    check(v::inventory_quantity(stock,storage,res,&before)&&
          v::logistics_assign(log,owner,worker,v::logistics_deposit_entity(log,deposit),storage)==v::LOGISTICS_OK,"assign real far-bank gathering");
    const uint64_t step_ns=cfg->step_ns;
    const uint64_t max_ticks=240ULL*(1000000000ULL/cfg->step_ns);
    uint64_t steps=0;uint32_t deck_samples=0;bool extracted=false,return_deck=false;
    for(;steps<max_ticks;++steps){
        check(v::actors_tick(actors,float(double(step_ns)*1e-9))&&v::logistics_tick(log,step_ns),"actual tick");
        const auto *t=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,worker,world.scene.local));
        v::LogisticsTask task{};
        check(t&&v::logistics_task(log,worker,&task),"worker task/transform");
        const auto p=t->translation;
        if(task.phase==v::LOGISTICS_EXTRACTING||task.phase==v::LOGISTICS_TO_STORAGE)extracted=true;
        if(p.x>=x0&&p.x<x1&&p.z>=z0&&p.z<z1){
            check(p.y==bridge.height,"worker on actual deck height");
            ++deck_samples;if(extracted)return_deck=true;
        }
        check(v::inventory_quantity(stock,storage,res,&quantity),"storage quantity");
        if(quantity>before)break;
        if(task.phase==v::LOGISTICS_PAUSED){
            fprintf(stderr,"Gather paused: phase=%u status=%u position=(%.2f,%.2f)\n",unsigned(task.phase),unsigned(task.status),p.x,p.z);
            break;
        }
    }
    check(quantity>before&&deck_samples&&extracted&&return_deck&&v::inventory_integrity(stock),"far-bank extraction, round-trip crossing and actual storage delivery");
    printf("Shipped gameplay: %u units, %u players, %.2fs; %u bridge samples, %llu units harvested across river and delivered.\n",
           cfg->spawn_count,cfg->player_count,double(steps+1)*double(step_ns)*1e-9,deck_samples,(unsigned long long)(quantity-before));
    check(v::logistics_cancel(log,owner,worker)==v::LOGISTICS_OK,"stop completed cross-river order");
    auto tick=[&](){
        return v::actors_tick(actors,float(double(step_ns)*1e-9))&&v::logistics_tick(log,step_ns)&&
            v::construction_tick(construction,step_ns)&&v::recruitment_tick(training,step_ns);
    };
    auto move_away=[&](e::EcsEntity unit,e::EcsEntity from){
        v::LogisticsAccess access{};
        check(v::logistics_building_access(log,owner,from,&access),"storage access for relocation");
        v::ActorView actor_data{};const auto *actor=v::world_actor_view(world,unit,&actor_data);
        check(actor!=nullptr,"relocating worker");
        const float radius=v::actor_collision_radius(world,unit),step=v::map_cell_size(world.map);
        for(unsigned ring=1;ring<=3;++ring)for(int dz=-int(ring);dz<=int(ring);++dz)for(int dx=-int(ring);dx<=int(ring);++dx){
            if(abs(dx)!=int(ring)&&abs(dz)!=int(ring))continue;
            const float x=access.x+dx*step,z=access.z+dz*step;
            if(hypotf(x-access.x,z-access.z)<access.range+2*radius||
               !v::map_footprint_clear(world.map,x,z,2*radius,2*radius))continue;
            if(v::actors_move(actors,owner,&unit,1,x,z)!=v::ACTORS_OK)continue;
            for(uint32_t t=0;t<10*(1000000000ULL/cfg->step_ns);++t){
                check(tick(),"real relocation tick");
                const auto *move=static_cast<const v::MoveOrder *>(e::ecs_get_const(world.ecs,unit,world.movement));
                if(move&&move->state==v::MOVE_ARRIVED){v::actors_stop(actors,owner,&unit,1);return true;}
                if(!move||move->state==v::MOVE_BLOCKED||move->state==v::MOVE_NO_PATH)break;
            }
        }
        return false;
    };
    check(move_away(worker,storage),"clear HQ access with real movement");
    uint32_t completed_recipes=0;
    for(uint32_t recipe_id=0;recipe_id<economy.recipe_count;++recipe_id){
        if(!economy.buildings[economy.recipes[recipe_id].building]->construction_ns)continue;
        const auto &recipe=economy.recipes[recipe_id];const auto &build=*economy.buildings[recipe.building];
        const auto *hq_transform=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,storage,world.scene.local));
        check(hq_transform!=nullptr,"HQ transform");
        const auto hq_pos=hq_transform->translation;
        e::EcsEntity site{};
        const float cell_size=v::map_cell_size(world.map);
        // The search bounds are metres derived from the actual workshop
        // footprint, not an implicit dependence on the old 2m cell size.
        const auto &shape=*c->buildings[recipe.building];
        const unsigned min_ring=unsigned(ceil(fmax(prefab_width(shape),prefab_depth(shape))*.5/cell_size));
        const unsigned max_ring=unsigned(ceil(fmax(prefab_width(shape),prefab_depth(shape))*4/cell_size));
        for(unsigned ring=min_ring;ring<max_ring&&!site.generation;++ring)
            for(int dz=-int(ring);dz<=int(ring)&&!site.generation;++dz)
                for(int dx=-int(ring);dx<=int(ring)&&!site.generation;++dx){
                    if(abs(dx)!=int(ring)&&abs(dz)!=int(ring))continue;
                    uint32_t cell{};float x{},z{};
                    if(!v::map_world_to_cell(world.map,hq_pos.x+float(dx)*cell_size,hq_pos.z+float(dz)*cell_size,&cell)||
                       !v::map_cell_center(world.map,cell,&x,&z))continue;
                    if(v::construction_place(construction,owner,recipe.building,x,z,&site)!=v::CONSTRUCTION_OK)site={};
                }
        check(site.generation,"place real workshop site near HQ");
        const auto *site_pos=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,site,world.scene.local));
        check(site_pos!=nullptr,"site transform");const auto site_center=site_pos->translation;
        check(v::logistics_recipe_start(log,owner,site,recipe_id)!=v::LOGISTICS_OK&&
              v::construction_assign(construction,owner,worker,site)!=v::CONSTRUCTION_OK,"unbuilt and empty site rejects work/recipe");
        e::EcsEntity builder{};
        auto collect=[&](v::ResourceAmount term){
            uint64_t have{};check(v::inventory_quantity(stock,site,term.resource,&have),"site stock");
            if(have>=term.quantity)return true;
            uint32_t selected=UINT32_MAX,dep=UINT32_MAX;double best=INFINITY;
            for(uint32_t i=0;i<cfg->spawn_count;++i){
                if(cfg->spawns[i].player!=local_player)continue;
                for(uint32_t j=0;j<economy.deposit_count;++j){
                    const auto &d=economy.deposits[j];uint64_t left{};
                    if(d.resource!=term.resource||(d.required_tool!=v::inventory_no_tool&&!v::inventory_has_equipped(stock,units[i],d.required_tool))||
                       !v::inventory_deposit_remaining(stock,v::logistics_deposit_entity(log,j),&left)||!left)continue;
                    const auto *pos=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,units[i],world.scene.local));
                    if(!pos)continue;
                    const double distance=hypot(double(d.x)-site_center.x,double(d.z)-site_center.z)+
                        hypot(double(d.x)-pos->translation.x,double(d.z)-pos->translation.z);
                    if(distance<best){best=distance;selected=i;dep=j;}
                }
            }
            if(selected==UINT32_MAX)return false;
            builder=units[selected];
            const auto assigned=v::logistics_assign(log,owner,builder,v::logistics_deposit_entity(log,dep),site);
            if(assigned!=v::LOGISTICS_OK){
                const auto &d=economy.deposits[dep];
                const auto *p=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,builder,world.scene.local));
                const float radius=v::actor_collision_radius(world,builder);
                uint32_t current{};float x{},z{};
                v::map_world_to_cell(world.map,p->translation.x,p->translation.z,&current);
                v::map_cell_center(world.map,current,&x,&z);
                fprintf(stderr,"Assign %u resource %u site %.1f %.1f from worker %u (%.2f %.2f) cell center %.2f %.2f clear %d, deposit %u (%.2f %.2f range %.2f)\n",
                    unsigned(assigned),term.resource,site_center.x,site_center.z,selected,p->translation.x,p->translation.z,x,z,
                    int(v::map_footprint_clear(world.map,x,z,2*radius,2*radius)),dep,d.x,d.z,d.interact_range);
                uint32_t legal=0;
                for(uint32_t j=0;j<v::map_cell_count(world.map);++j){
                    float px{},pz{};v::map_cell_center(world.map,j,&px,&pz);
                    if(hypotf(px-d.x,pz-d.z)<=d.interact_range&&v::map_footprint_clear(world.map,px,pz,2*radius,2*radius)){
                        ++legal;fprintf(stderr,"legal source cell %.2f %.2f\n",px,pz);
                    }
                }
                fprintf(stderr,"legal source cells %u\n",legal);
                return false;
            }
            for(uint32_t i=0;i<360*(1000000000ULL/cfg->step_ns);++i){
                if(!tick()||!v::inventory_quantity(stock,site,term.resource,&have))return false;
                if(have>=term.quantity){
                    v::logistics_cancel(log,owner,builder);
                    return true;
                }
                v::LogisticsTask t{};if(!v::logistics_task(log,builder,&t)||t.phase==v::LOGISTICS_PAUSED){
                    const auto *p=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,builder,world.scene.local));
                    fprintf(stderr,"Site supply paused resource=%u qty=%llu status=%u pos=%.2f %.2f\n",term.resource,(unsigned long long)have,unsigned(t.status),p?p->translation.x:0,p?p->translation.z:0);
                    return false;
                }
            }
            fprintf(stderr,"Material delivery timed out: resource %u, site %.1f %.1f\n",term.resource,site_center.x,site_center.z);
            return false;
        };
        for(uint32_t i=0;i<build.construction_input_count;++i){
            check(collect(build.construction_inputs[i]),"physically gather construction material");
            if(i+1<build.construction_input_count)check(move_away(builder,site),"clear site access between deliveries");
        }
        check(builder.generation&&v::construction_assign(construction,owner,builder,site)==v::CONSTRUCTION_OK,"assign worker at site");
        bool finished=false;uint64_t used_ticks=0;
        for(;used_ticks<(build.construction_ns/step_ns+120*(1000000000ULL/cfg->step_ns));++used_ticks){
            check(tick(),"actual construction tick");
            v::BuildingView b_data{};const auto *b=v::world_building_view(world,site,&b_data);
            if(b&&b->finished){finished=true;break;}
        }
        check(finished,"real workshop built");
        check(move_away(builder,site),"clear production access");
        for(uint32_t i=0;i<recipe.input_count;++i){
            check(collect(recipe.inputs[i]),"physically supply recipe input");
            if(builder.generation)check(move_away(builder,site),"clear input access");
        }
        uint64_t initial_output{},produced{};
        check(v::inventory_quantity(stock,site,recipe.outputs[0].resource,&initial_output)&&
              v::logistics_recipe_start(log,owner,site,recipe_id)==v::LOGISTICS_OK,"start actual recipe after construction");
        for(uint64_t i=0;i<recipe.duration_ns/step_ns+2;++i)check(tick(),"timed recipe tick");
        check(v::inventory_quantity(stock,site,recipe.outputs[0].resource,&produced)&&produced==initial_output+recipe.outputs[0].quantity,"finished production yields counted output");
        uint64_t prior_hq{},after_hq{};
        check(v::inventory_quantity(stock,storage,recipe.outputs[0].resource,&prior_hq)&&
              v::logistics_haul(log,owner,builder,site,storage,recipe.outputs[0])==v::LOGISTICS_OK,"actual output haul");
        for(uint32_t i=0;i<360*(1000000000ULL/cfg->step_ns);++i){
            check(tick()&&v::inventory_quantity(stock,storage,recipe.outputs[0].resource,&after_hq),"haul tick");
            if(after_hq>prior_hq)break;
            v::LogisticsTask t{};if(!v::logistics_task(log,builder,&t)||t.phase==v::LOGISTICS_PAUSED)break;
        }
        check(after_hq==prior_hq+recipe.outputs[0].quantity&&v::inventory_integrity(stock),"finished products physically hauled to HQ");
        printf("Shipped production: site at %.1f,%.1f, real construction %.2fs incl. approach, %llu %s produced and hauled to HQ.\n",
               site_center.x,site_center.z,double(used_ticks+1)*double(step_ns)*1e-9,
               (unsigned long long)recipe.outputs[0].quantity,prefab_name(*c->resources[recipe.outputs[0].resource]));
        check(v::logistics_cancel(log,owner,builder)==v::LOGISTICS_OK&&move_away(builder,storage),"clear HQ access for later production");
        ++completed_recipes;
    }
    check(completed_recipes>=2,"all authored production recipes built, produced and hauled");
    // Extend the shipped map acceptance, not just the small subsystem fixture:
    // actual workshop outputs become a tool and a trained, initially empty
    // worker. Missing recruitment input follows normal extraction and hauling.
    v::BuildingView headquarters_data{};const auto *headquarters=v::world_building_view(world,storage,&headquarters_data);
    check(headquarters&&headquarters->finished,"finished training facility");
    const uint32_t building=headquarters->definition;
    uint32_t recruit=UINT32_MAX,missing_best=UINT32_MAX;
    for(uint32_t i=0;i<economy.recruitment_count;++i){
        const auto &r=economy.recruitments[i];
        if(r.building!=building||starter_tool(economy,r.actor)==v::inventory_no_tool)continue;
        uint32_t missing=0;
        for(uint32_t j=0;j<r.input_count;++j){
            uint64_t have{};check(v::inventory_quantity(stock,storage,r.inputs[j].resource,&have),"check training stock");
            missing+=have<r.inputs[j].quantity;
        }
        if(missing<missing_best){recruit=i;missing_best=missing;}
    }
    check(recruit<economy.recruitment_count,"authored material training choice");
    const auto &training_def=economy.recruitments[recruit];
    for(uint32_t i=0;i<training_def.input_count;++i){
        const auto required=training_def.inputs[i];uint64_t have{};
        check(v::inventory_quantity(stock,storage,required.resource,&have),"training inputs");
        if(have>=required.quantity)continue;
        uint32_t unit_index=UINT32_MAX,dep=UINT32_MAX;double best=INFINITY;
        const auto *ht=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,storage,world.scene.local));
        check(ht!=nullptr,"training HQ position");
        for(uint32_t j=0;j<cfg->spawn_count;++j){
            if(cfg->spawns[j].player!=local_player)continue;
            v::InventoryTotals held{};check(v::inventory_totals(stock,units[j],&held),"worker stock");
            const auto *pos=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,units[j],world.scene.local));
            if(!pos)continue;
            for(uint32_t k=0;k<economy.deposit_count;++k){
                const auto &d=economy.deposits[k];
                uint64_t left{};
                if(d.resource!=required.resource||(d.required_tool!=v::inventory_no_tool&&!v::inventory_has_equipped(stock,units[j],d.required_tool))||
                   !v::inventory_deposit_remaining(stock,v::logistics_deposit_entity(log,k),&left)||!left)continue;
                double length=hypot(double(pos->translation.x)-d.x,double(pos->translation.z)-d.z)+
                              hypot(double(ht->translation.x)-d.x,double(ht->translation.z)-d.z);
                if(length<best){best=length;unit_index=j;dep=k;}
            }
        }
        check(unit_index!=UINT32_MAX&&v::logistics_assign(log,owner,units[unit_index],
              v::logistics_deposit_entity(log,dep),storage)==v::LOGISTICS_OK,"assign real training material delivery");
        for(uint64_t j=0;j<360*(1000000000ULL/cfg->step_ns);++j){
            check(tick()&&v::inventory_quantity(stock,storage,required.resource,&have),"training material tick");
            if(have>=required.quantity)break;
            v::LogisticsTask t{};check(v::logistics_task(log,units[unit_index],&t)&&t.phase!=v::LOGISTICS_PAUSED,"training material order");
        }
        check(have>=required.quantity&&v::logistics_cancel(log,owner,units[unit_index])==v::LOGISTICS_OK&&
              move_away(units[unit_index],storage),"deliver training resource and clear actual access");
    }
    // A real crafted tool, not an item seeded after bootstrap.
    const uint32_t tool=starter_tool(economy,training_def.actor);
    uint32_t craft=UINT32_MAX;
    for(uint32_t i=0;i<economy.recipe_count;++i){
        const auto &r=economy.recipes[i];
        if(r.building!=building)continue;
        for(uint32_t j=0;j<r.output_count;++j)if(r.outputs[j].resource==tool){craft=i;break;}
        if(craft<economy.recipe_count)break;
    }
    uint64_t tools_before{},tools_after{};
    check(craft<economy.recipe_count&&v::inventory_quantity(stock,storage,tool,&tools_before)&&
          v::logistics_recipe_start(log,owner,storage,craft)==v::LOGISTICS_OK,"craft compatible tool from real outputs");
    for(uint64_t i=0;i<economy.recipes[craft].duration_ns/step_ns+2;++i)check(tick(),"crafting ticks");
    check(v::inventory_quantity(stock,storage,tool,&tools_after)&&tools_after>tools_before,"actual tool output");
    const uint32_t before_population=v::actors_stats(actors).actors;
    check(v::recruitment_start(training,owner,storage,recruit)==v::RECRUITMENT_OK,"start material recruitment");
    for(uint64_t i=0;i<training_def.duration_ns/step_ns+2;++i)check(tick(),"training ticks");
    v::RecruitmentTask completed{};v::InventoryTotals newborn{};
    check(v::recruitment_task(training,storage,&completed)&&completed.phase==v::RECRUITMENT_COMPLETE&&
          completed.spawned.generation&&v::actors_stats(actors).actors==before_population+1&&
          v::inventory_totals(stock,completed.spawned,&newborn)&&!newborn.units&&newborn.equipped_slots==0,
          "actual trained empty worker");
    uint32_t equip_slot{};check(v::inventory_choose_slot(stock,completed.spawned,tool,&equip_slot),"authored compatible slot");
    check(v::logistics_equip_slot_from_storage(log,owner,completed.spawned,storage,equip_slot,tool)==v::INVENTORY_OK&&
          v::inventory_totals(stock,completed.spawned,&newborn)&&v::inventory_has_equipped(stock,completed.spawned,tool)&&
          v::inventory_quantity(stock,storage,tool,&tools_before)&&tools_before+1==tools_after,
          "physical new worker equip uses crafted warehouse stock");
    // The recruited person must actually work with its new item.
    uint32_t work_deposit=UINT32_MAX;double distance=INFINITY;
    const auto *born=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,completed.spawned,world.scene.local));
    check(born!=nullptr,"newborn world transform");
    for(uint32_t i=0;i<economy.deposit_count;++i){
        const auto &d=economy.deposits[i];uint64_t remaining{};
        if(d.required_tool!=tool||!v::inventory_has_equipped(stock,completed.spawned,tool)||!v::inventory_deposit_remaining(stock,v::logistics_deposit_entity(log,i),&remaining)||!remaining)continue;
        const double length=hypot(double(born->translation.x)-d.x,double(born->translation.z)-d.z);
        if(length<distance){distance=length;work_deposit=i;}
    }
    check(work_deposit<economy.deposit_count,"newborn tool has live authored deposit");
    const uint32_t harvested=economy.deposits[work_deposit].resource;
    uint64_t initial_harvest{},final_harvest{};
    check(v::inventory_quantity(stock,storage,harvested,&initial_harvest)&&
          v::logistics_assign(log,owner,completed.spawned,v::logistics_deposit_entity(log,work_deposit),storage)==v::LOGISTICS_OK,
          "newborn actual gather assignment");
    for(uint64_t i=0;i<360*(1000000000ULL/cfg->step_ns);++i){
        check(tick()&&v::inventory_quantity(stock,storage,harvested,&final_harvest),"newborn actual work tick");
        if(final_harvest>initial_harvest)break;
        v::LogisticsTask t{};check(v::logistics_task(log,completed.spawned,&t)&&t.phase!=v::LOGISTICS_PAUSED,"newborn gather route");
    }
    check(final_harvest>initial_harvest&&v::inventory_integrity(stock),"newborn completed actual delivery");
    printf("Shipped recruitment: %s trained, %s crafted/equipped, population %u -> %u; new worker delivered %llu %s.\n",
        prefab_name(*c->actors[training_def.actor]),prefab_name(*c->resources[tool]),before_population,before_population+1,
        (unsigned long long)(final_harvest-initial_harvest),prefab_name(*c->resources[harvested]));
    v::recruitment_destroy(training);
    free(units);free(spawns);free(hq);free(players);
    v::construction_destroy(construction);v::logistics_destroy(log);v::actors_destroy(actors);v::world_destroy(&world);v::economy_definitions_destroy(&economy);
    a::asset_server_destroy(server);
}
