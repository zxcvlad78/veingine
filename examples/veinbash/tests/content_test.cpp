#include "content/content.hpp"
#include "simulation/world/world.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/actors/actors.hpp"
#include "veingine/ecs/component.hpp"
#include "asset_wait.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/server.hpp"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace veingine::examples::veinbash;
namespace {
void check(bool valid, const char *label, const char *error = "") {
    if (!valid) {
        fprintf(stderr, "Veinbash content: %s (%s)\n", label, error);
        exit(1);
    }
}
const ContentLimits limits{4096, 1 << 20, 4 << 20, 1 << 16, 1000000};
bool load(Content *c, const char *text, char *error, size_t capacity, const ContentLimits &l = limits) {
    return content_load(c, text, strlen(text), l, error, capacity);
}
constexpr char generated[] =
    "local prefabs,starts={},{};for i=130,1,-1 do  prefabs[#prefabs+1]={id='res:'..i,components={identity={name='Resource '..i},item_mass={unit_m"
    "ass=i}}}; prefabs[#prefabs+1]={id='actor:'..i,components={identity={name='Actor '..i},mesh={key='units/'..i..'.mesh'},health={hp=i},motion={"
    "speed=1,radius=.5}}}; prefabs[#prefabs+1]={id='building:'..i,components={identity={name='Building '..i},mesh={key='b/'..i..'.mesh'},health={"
    "hp=100},footprint={width=1,depth=1}}}; starts[#starts+1]={id='start:'..i,building='building:'..i,x=i,z=0};end;local costs={}; for i=1,22500 "
    "do costs[i]=1 end;return {version=3,prefabs=prefabs,map={columns=150,rows=150,cell_size=2,costs=costs,starts=starts}}";
constexpr char minimal[] =
    "return {version=3,prefabs={{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=4,depth=4}}"
    "}},map={columns=2,rows=2,cell_size=10,costs={1,1,1,1},starts={{id='start',building='hall',x=0,z=0}}}}";
void invalid(Content *c, const char *source, const char *label) {
    char error[256]{};
    const auto *old_strings = c->strings;
    const auto old_count = c->start_count;
    const auto old_bytes = c->allocated_bytes;
    check(!load(c, source, error, sizeof(error)) && *error, label, error);
    check(c->strings == old_strings && c->start_count == old_count && c->allocated_bytes == old_bytes,
          "failed load preserves old content");
}
} // namespace
int main(int argc, char **argv) {
    check(argc == 1 || argc == 3, "arguments: optional fixture root and key");
    char error[512]{};
    Content c{};
    check(load(&c, generated, error, sizeof(error)), "arbitrary generated definitions", error);
    check(c.resource_count == 130 && c.actor_count == 130 && c.building_count == 130 &&
              c.start_count == 130 && c.terrain.columns == 150 && c.terrain.rows == 150 &&
              c.terrain.cell_size == 2 && c.map_width == 300 && c.map_depth == 300 &&
              c.terrain.costs[22499] == 1,
          "no fixed 32-element definition cap");
    uint32_t resource = UINT32_MAX, actor = UINT32_MAX, building = UINT32_MAX, start = UINT32_MAX;
    check(content_find_resource(c, "res:42", &resource) && content_find_actor(c, "actor:42", &actor) &&
              content_find_building(c, "building:42", &building) &&
              content_find_start(c, "start:42", &start) && prefab_unit_mass(*c.resources[resource]) == 42 &&
              prefab_hp(*c.actors[actor]) == 42 && c.starts[start].building == building && c.starts[start].x == 42 &&
              !strcmp(prefab_mesh(*c.buildings[building]), "b/42.mesh"),
          "stable sorted keys and resolved dense IDs");
    check(resource != 42 && actor != 42 && c.allocated_bytes <= limits.max_host_bytes && c.strings,
          "IDs are indices not numeric name suffixes, persistent budget");
    {
        constexpr char hybrid_source[]=R"LUA(
return {version=3,prefabs={
 {id='hybrid',components={identity={name='Mobile assembly'},mesh={key='assembly.mesh'},health={hp=18},motion={speed=1,radius=.8},footprint={width=1,depth=1},item_mass={unit_mass=3}}},
 {id='hall',components={footprint={width=1,depth=1}}},
 {id='scenery',components={mesh={key='scenery.mesh'}}}},
 map={columns=8,rows=8,cell_size=2,costs=(function() local c={} for i=1,64 do c[i]=1 end return c end)(),starts={{id='start',building='hall',x=-5,z=-5}}}}
)LUA";
        Content hybrid{};check(load(&hybrid,hybrid_source,error,sizeof(error)),"independent overlapping capabilities",error);
        uint32_t p{},r{},a{},b{};
        check(hybrid.prefab_count==3&&hybrid.resource_count==1&&hybrid.actor_count==1&&hybrid.building_count==2&&
              content_find_prefab(hybrid,"hybrid",&p)&&content_find_resource(hybrid,"hybrid",&r)&&
              content_find_actor(hybrid,"hybrid",&a)&&content_find_building(hybrid,"hybrid",&b)&&
              hybrid.resources[r]==hybrid.actors[a]&&hybrid.actors[a]==hybrid.buildings[b]&&hybrid.buildings[b]==hybrid.prefabs+p&&
              prefab_unit_mass(*hybrid.resources[r])==3&&prefab_motion(*hybrid.actors[a])&&prefab_footprint(*hybrid.buildings[b])&&
              !prefab_attack(*hybrid.actors[a]),"one composition shared by every matching catalog, absent capability explicit");
        {
            namespace e=veingine::ecs;namespace scene=veingine::scene;
            World world{};e::EcsEntity owner{},hq{},mover{};
            uint32_t hall{};check(content_find_building(hybrid,"hall",&hall)&&world_create(&world,&hybrid,{{12,32,32},1<<20,1<<20}),"mixed composed world");
            check(world_add_player(&world,hall,&owner)==e::ECS_OK&&world_place_headquarters(&world,owner,-5,-5,&hq)==PLACEMENT_OK,"actual static HQ");
            check(world_check_building_placement(&world,owner,b,3,3)==PLACEMENT_INVALID,"mixed Motion/Footprint cannot install static stamp");
            auto *actors=actors_create(&world,{4,2,1<<20,64,4,8});const ActorSpawn spawn{owner,a,-3,-1};
            check(actors&&actors_spawn(actors,&spawn,1,&mover)==ACTORS_OK&&e::ecs_has(world.ecs,mover,world.footprint)&&
                  !world_placed_footprint(world,mover)&&!e::ecs_has(world.ecs,mover,world.construction_state)&&world_identity(world,mover)!=0,
                  "mixed mobile prefab is actual native actor with enclosing circle and no static stamp");
            const auto rev=map_revision(world.map);check(actors_move(actors,owner,&mover,1,3,-1)==ACTORS_OK,"mixed physical move");
            for(uint32_t tick=0;tick<48;++tick)check(actors_tick(actors,.25f),"mixed movement tick");
            const auto *pose=static_cast<const scene::Transform *>(e::ecs_get_const(world.ecs,mover,world.scene.local));
            check(pose&&pose->translation.x==3&&pose->translation.z==-1&&map_revision(world.map)==rev,"moving mixed prefab reaches goal without invalidating global static terrain");
            actors_destroy(actors);world_destroy(&world);
        }
        invalid(&hybrid,"return {version=3,prefabs={{id='bad',components={motion={speed=1,radius=1},footprint={width=1,depth=1}}}},map={columns=2,rows=2,cell_size=2,costs={1,1,1,1},starts={{id='bad',building='bad',x=0,z=0}}}}","mixed mobile headquarters rejected at load");
        invalid(&hybrid,"return {version=3,prefabs={{id='bad',components={unknown={}}}},map={}}","unknown component rejected");
        content_destroy(&hybrid);
    }
    {
        struct alignas(64) Custom {float weight;};
        const veingine::schema::Property fields[]{{"weight","Weight",veingine::schema::PropertyType::f32,offsetof(Custom,weight),0}};
        const veingine::schema::Schema custom{"custom","Custom",fields,nullptr,{sizeof(Custom),alignof(Custom),veingine::ecs::ECS_ARCHETYPE},1,false};
        const veingine::schema::Schema tag{"marker","Marker",nullptr,nullptr,{0,1,veingine::ecs::ECS_ARCHETYPE},0,false};
        const veingine::schema::Schema *extra[]{&custom,&tag};auto custom_limits=limits;custom_limits.additional_schemas=extra;custom_limits.additional_schema_count=2;
        constexpr char authored[]=R"LUA(local costs={} for i=1,36 do costs[i]=1 end return {version=3,prefabs={
 {id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=1},footprint={width=1,depth=1},custom={weight=3.25},marker={}}},
 {id='landmark',components={mesh={key='rock.mesh'},footprint={width=.75,depth=.5},custom={weight=6.5},marker={}}},
 {id='tagonly',components={marker={}}}, {id='invisible_mover',components={motion={speed=1,radius=.2}}}},map={columns=6,rows=6,cell_size=2,costs=costs,starts={{id='start',building='hall',x=0,z=0}},objects={{prefab='landmark',x=3,z=3,yaw=.4,scale=2},{prefab='tagonly',x=-3,z=3,yaw=0,scale=1},{prefab='landmark',x=-3,z=1,yaw=0,scale=1.75,components={footprint={width=.6,depth=.8,foundation_max_height_delta=.125}}}}}})LUA";
        Content moddable{};check(load(&moddable,authored,error,sizeof(error),custom_limits),"caller registered custom prefab components",error);
        uint32_t i{},j{};check(content_find_prefab(moddable,"hall",&i)&&content_find_prefab(moddable,"tagonly",&j),"custom prefabs found");
        const auto *value=static_cast<const Custom *>(prefab_component(moddable.prefabs[i],custom));
        check(value&&reinterpret_cast<uintptr_t>(value)%alignof(Custom)==0&&value->weight==3.25f&&
              prefab_component(moddable.prefabs[i],tag)&&prefab_component(moddable.prefabs[j],tag)&&!prefab_component(moddable.prefabs[j],custom),"over-aligned custom payload and zero-size tags");
        namespace e=veingine::ecs;
        World world{};check(world_create(&world,&moddable,{{16,32,32},1<<20,1<<20}),"live prefab component registry");
        e::EcsEntity owner{},hall{},marker{};
        check(world_add_player(&world,0,&owner)==e::ECS_OK&&world_place_headquarters(&world,owner,0,0,&hall)==PLACEMENT_OK,"actual composed hall");
        check(world_spawn_prefab(world,moddable.prefabs[j],{},1,&marker)==e::ECS_OK,"tag-only runtime entity without actor/building assumptions");
        const auto *custom_binding=veingine::ecsdb::database_find(world.prefab_database,custom.key);
        const auto *tag_binding=veingine::ecsdb::database_find(world.prefab_database,tag.key);
        const auto landmark=world_map_object(world,0),nonvisual=world_map_object(world,1);
        const auto *placed=world_placed_footprint(world,landmark);
        const auto *shape=static_cast<const Footprint *>(e::ecs_get_const(world.ecs,landmark,world.footprint));
        const auto *payload=static_cast<const Custom *>(e::ecs_get_const(world.ecs,landmark,custom_binding->component));
        uint32_t landmark_id{};check(content_find_prefab(moddable,"landmark",&landmark_id)&&landmark.generation&&nonvisual.generation&&
            world_prefab(world,landmark)==moddable.prefabs+landmark_id&&world_prefab(world,nonvisual)==moddable.prefabs+j&&
            !moddable.objects[0].mesh&&!moddable.objects[0].width&&!moddable.objects[0].depth&&
            !strcmp(map_object_mesh(moddable,moddable.objects[0]),"rock.mesh")&&payload&&payload->weight==6.5f&&shape&&shape->width==1.5f&&shape->depth==1.f&&
            placed&&placed->active&&e::ecs_has(world.ecs,landmark,tag_binding->component)&&e::ecs_has(world.ecs,nonvisual,tag_binding->component)&&
            !world_placed_footprint(world,nonvisual)&&world_identity(world,landmark)&&world_identity(world,nonvisual)&&
            world_resolve_identity(world,world_identity(world,landmark))==landmark,"named placement native custom payload, tags, scaled exact footprint, identity and nonvisual composition");
        const auto overridden=world_map_object(world,2);
        const auto *actual_override=static_cast<const Footprint *>(e::ecs_get_const(world.ecs,overridden,world.footprint));
        const auto *override_stamp=world_placed_footprint(world,overridden);
        TerrainCellRect expected_override{};
        check(overridden.generation&&world_prefab(world,overridden)==world_prefab(world,landmark)&&actual_override&&
            actual_override->width==.6f&&actual_override->depth==.8f&&actual_override->foundation_max_height_delta==.125f&&
            override_stamp&&override_stamp->active&&map_footprint_cells(world.map,-3,1,.6f,.8f,&expected_override)&&
            override_stamp->cells.x0==expected_override.x0&&override_stamp->cells.x1==expected_override.x1&&
            override_stamp->cells.z0==expected_override.z0&&override_stamp->cells.z1==expected_override.z1&&
            world_identity(world,overridden)&&shape->width==1.5f&&shape->depth==1.f,
            "native instance override replaces default physical footprint independently of visual scale, same prefab and exact stamp");
        uint16_t occupied{};const uint32_t cell=placed->cells.x0+placed->cells.z0*map_columns(world.map);
        check(map_occupancy_count(world.map,cell,&occupied)&&occupied==1,"named placement exact installed contribution");
        MapOccupancyChange release{};check(world_prepare_occupancy_release(world,landmark,&release)&&world_commit_occupancy_release(world,landmark,release)&&
             !world_commit_occupancy_release(world,landmark,release)&&map_occupancy_count(world.map,cell,&occupied)&&!occupied,"named stamp releases exact previous rectangle once");
        check(custom_binding&&tag_binding&&e::ecs_has(world.ecs,hall,world.footprint)&&e::ecs_has(world.ecs,hall,world.health)&&
              !e::ecs_has(world.ecs,hall,world.motion)&&e::ecs_has(world.ecs,hall,tag_binding->component)&&
              e::ecs_has(world.ecs,marker,tag_binding->component)&&!e::ecs_has(world.ecs,marker,world.health)&&
              !e::ecs_has(world.ecs,marker,world.motion)&&!e::ecs_has(world.ecs,marker,world.footprint)&&e::ecs_has(world.ecs,marker,world.prefab),"actual ECS capability membership");
        auto *runtime=static_cast<Custom *>(e::ecs_get(world.ecs,hall,custom_binding->component));
        check(runtime&&runtime->weight==3.25f,"native custom payload");runtime->weight=7.f;
        check(value->weight==3.25f&&runtime->weight==7.f,"runtime custom component does not mutate prefab source");
        uint32_t mover_definition{};check(content_find_actor(moddable,"invisible_mover",&mover_definition),"motion capability without graphic or health schema");
        auto *actors=actors_create(&world,{4,2,1<<20,64,4,8});e::EcsEntity mover{};
        const ActorSpawn spawn{owner,mover_definition,-5,-5};
        check(actors&&actors_spawn(actors,&spawn,1,&mover)==ACTORS_OK&&world_motion(world,mover)&&world_alive(world,mover)&&
              !e::ecs_has(world.ecs,mover,world.health)&&!world_attack(world,mover)&&!prefab_mesh(*world_prefab(world,mover)),"actual nonvisual healthless mover with native capability");
        check(actors_move(actors,owner,&mover,1,5,-5)==ACTORS_OK,"authorize motion without health");
        for(uint32_t tick=0;tick<50;++tick)check(actors_tick(actors,.25f),"independent motion tick");
        const auto *pos=static_cast<const veingine::scene::Transform *>(e::ecs_get_const(world.ecs,mover,world.scene.local));
        check(pos&&pos->translation.x==5&&pos->translation.z==-5,"motion-only entity physically reaches goal");
        actors_destroy(actors);
        world_destroy(&world);
        content_destroy(&moddable);
    }
    uint32_t unchanged = 99;
    check(!content_find_actor(c, "unknown", &unchanged) && unchanged == 99, "missing key preserves output");
    {
        Content elevated{};
        constexpr char terrain[] =
            "return {version=3,prefabs={{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=1},footprint={width=1,depth=1}}}}"
    ",map={columns=2,rows=1,cell_size=2,costs={1,1},heights={3,3,10,3,3,10},max_gradient=1,starts={{id='start',building='hall',x=-1,z=0}}}}";
        check(load(&elevated,terrain,error,sizeof(error)) && elevated.terrain.heights &&
              elevated.terrain.costs[0]==1 && elevated.terrain.costs[1]==0 &&
              elevated.terrain.max_gradient==1,"height schema and derived slope costs",error);
        invalid(&elevated,
            "return {version=3,prefabs={},map={columns=1,rows=1,cell_size=1,costs={1},heights={0,0,0,0}}}",
            "heights require max_gradient");
        invalid(&elevated,
            "return {version=3,prefabs={},map={columns=1,rows=1,cell_size=1,costs={1},heights={0,0,0},max_gradient=1}}",
            "malformed height count");
        invalid(&elevated,
            "return {version=3,prefabs={},map={columns=1,rows=1,cell_size=1,costs={1},heights={0,0,0,0/0},max_gradient=1}}",
            "nonfinite height");
        content_destroy(&elevated);
    }
    {
        constexpr char object_source[] =
            "return {version=3,prefabs={{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=1},footprint={width=1,depth=1}}}}"
    ",map={columns=4,rows=4,cell_size=2,costs={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},starts={{id='start',building='hall',x=-3,z=-3}},objects={{mesh='t"
    "rees/one.mesh',x=1,z=1,yaw=.4,scale=2,width=.7,depth=.9},{mesh='plants/one.mesh',x=3,z=1,yaw=0,scale=1,width=0,depth=0}},paths={{x0=-3,z0=1,"
    "x1=3,z1=1,width=2,cost=1}}}}";
        Content layout{};
        check(load(&layout, object_source, error, sizeof(error)) && layout.object_count == 2 &&
                  layout.path_count == 1 && !strcmp(layout.objects[0].mesh, "trees/one.mesh") &&
                  layout.objects[0].width == .7f && layout.objects[0].scale == 2 &&
                  layout.objects[1].width == 0 && layout.paths[0].width == 2,
              "ordered map layout loaded", error);
        const auto *old_objects = layout.objects;
        const auto *old_paths = layout.paths;
        const char *prefix =
            "return {version=3,prefabs={{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=1},footprint={width=.4,depth=.4}}"
    "}},map={columns=2,rows=2,cell_size=2,costs={1,1,1,1},starts={{id='start',building='hall',x=-1,z=-1}},";
        const char *bad[]{
            "objects={{prefab='unknown',x=0,z=0,yaw=0,scale=1}}}}",
            "objects={{prefab='hall',mesh='tree.mesh',x=0,z=0,yaw=0,scale=1}}}}",
            "objects={{prefab='hall',width=1,x=0,z=0,yaw=0,scale=1}}}}",
            "objects={{prefab='hall',x=0,z=0,yaw=0,scale=1,components={footprint={width=.2,depth=-1}}}}}}",
            "objects={{prefab='hall',x=0,z=0,yaw=0,scale=1,components={health={hp=3}}}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=1,depth=1,components={footprint={width=1,depth=1}}}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=0,depth=1}}}}",
            "objects={{mesh='tree.mesh',x=1.9,z=0,yaw=0,scale=1,width=1,depth=1}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=0,width=0,depth=0}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0/0,scale=1,width=0,depth=0}}}}",
            "objects={{mesh='../tree.mesh',x=0,z=0,yaw=0,scale=1,width=0,depth=0}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=1,depth=1,harvest=false}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=1,depth=1,harvest={resource='wood',quantity=0,work_ns=1,interact_range=2}}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=1,depth=1,harvest={resource='wood',quantity=1.5,work_ns=1,interact_range=2}}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=1,depth=1,harvest={resource='wood',quantity=1,work_ns=0,interact_range=2}}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=1,depth=1,harvest={resource='wood',quantity=1,work_ns=1,interact_range=-2}}}}}",
            "paths={{x0=0,z0=0,x1=0,z1=0,width=1,cost=1}}}}",
            "paths={{x0=0,z0=0,x1=1,z1=0,width=1,cost=0}}}}",
            "paths={{x0=0,z0=0,x1=1,z1=0,width=1,cost=65536}}}}"
        };
        char rejected[1024];
        for (const char *tail : bad) {
            const int n = snprintf(rejected, sizeof(rejected), "%s%s", prefix, tail);
            check(n > 0 && size_t(n) < sizeof(rejected), "fixture size");
            invalid(&layout, rejected, "invalid static object/path schema");
            check(layout.objects == old_objects && layout.paths == old_paths, "map layout rollback");
        }
        auto small = limits;
        small.max_entries = 4;
        check(!load(&layout, object_source, error, sizeof(error), small) &&
                  layout.objects == old_objects && layout.paths == old_paths,
              "objects and paths count against aggregate limits");
        content_destroy(&layout);
        check(!layout.objects && !layout.paths && !layout.object_count && !layout.path_count,
              "layout ownership destroyed");
    }
    invalid(&c, "return {version=7}", "unsupported format version");
    invalid(&c,
            "return {version=3,prefabs={},map={columns=2,rows=2,cell_size=10,costs={1,1,1},starts={}}}",
            "terrain wrong length");
    invalid(&c,
            "return {version=3,prefabs={},map={columns=1,rows=1,cell_size=10,costs={-1},starts={}}}",
            "negative terrain cost");
    invalid(&c,
            "return {version=3,prefabs={},map={columns=1,rows=1,cell_size=0,costs={1},starts={}}}",
            "invalid cell size");
    invalid(&c,
            "return {version=3,prefabs={{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=4,depth=4}}"
    "}},map={columns=2,rows=2,cell_size=10,costs={1,1,1,0},starts={{id='start',building='hall',x=0,z=0}}}}",
            "start footprint crosses blocked terrain");

    invalid(&c,
            "return {version=3,prefabs={},map={columns=1,rows=1,cell_size=10,costs={1},starts={}}}",
            "missing start site");
    invalid(&c,
            "return {version=3,prefabs={{id='r',components={identity={name='R'},item_mass={unit_mass=1}}},\n"
    "{id='r',components={identity={name='Duplicate'},item_mass={unit_mass=1}}},\n"
    "{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=4,depth=4}}}},map={columns=2,rows=2,ce"
    "ll_size=10,costs={1,1,1,1},starts={{id='start',building='hall',x=0,z=0}}}}",
            "duplicate definition key");
    invalid(&c,
            "return {version=3,prefabs={[2]={id='r',components={identity={name='R'},item_mass={unit_mass=1}}}},map={columns=1,rows=1,cell_size=10,costs={"
    "1},starts={}}}",
            "array hole");
    invalid(&c,
            "return {version=3,prefabs={{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=4,depth=4}}"
    "}},map={columns=2,rows=2,cell_size=10,costs={1,1,1,1},starts={{id='start',building='missing',x=0,z=0}}}}",
            "unknown start building reference");
    invalid(&c,
            "return {version=3,prefabs={{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=4,depth=4}}"
    "}},map={columns=2,rows=2,cell_size=10,costs={1,1,1,1},starts={{id='start',building='hall',x=9,z=0}}}}",
            "building footprint outside map");
    invalid(&c,
            "return {version=3,prefabs={{id='r',components={identity={name='R'},item_mass={unit_mass=0/0}}}},map={columns=1,rows=1,cell_size=10,costs={1}"
    ",starts={}}}",
            "nonfinite numeric value");
    invalid(&c,
            "return {version=3,prefabs={{id='r',components={identity={name='R'},item_mass={unit_mass='1'}}}},map={columns=1,rows=1,cell_size=10,costs={1}"
    ",starts={}}}",
            "numeric string rejected");
    invalid(&c,
            "return {version=3,prefabs={{id='hall',components={identity={name='Hall'},mesh={key='../escape.mesh'},health={hp=100},footprint={width=4,dept"
    "h=4}}}},map={columns=2,rows=2,cell_size=10,costs={1,1,1,1},starts={{id='start',building='hall',x=0,z=0}}}}",
            "unsafe resource path");
    invalid(&c,
            "return {version=3,prefabs={{id='r',components={identity={name='R'},item_mass={unit_mass=1,unused=true}}}},map={columns=1,rows=1,cell_size=10"
    ",costs={1},starts={}}}",
            "unknown property not silently ignored");
    invalid(&c,
            "return {version=3,prefabs={{id='bad id',components={identity={name='R'},item_mass={unit_mass=1}}}},map={columns=1,rows=1,cell_size=10,costs="
    "{1},starts={}}}",
            "invalid stable key");
    {
        const auto *old=c.strings;
        const char invalid_prefab[]="return {version=3,prefabs={{id='diagnostic_fixture',components={item_mass={unused=true}}}},map={columns=1,rows=1,cell_size=10,costs={1},starts={}}}";
        check(!load(&c,invalid_prefab,error,sizeof(error))&&c.strings==old&&
              strstr(error,"diagnostic_fixture")&&strstr(error,"unknown field")&&
              strstr(error,"component=item_mass")&&strstr(error,"field=unused"),
              "actual content load reports prefab, component and field without replacing old content",error);
        printf("Veinbash diagnostic: %s\n",error);
    }
    invalid(&c, "while true do end", "restricted instruction budget");
    const auto *old = c.strings;
    auto restricted = limits;
    restricted.max_entries = 2;
    check(!load(&c, generated, error, sizeof(error), restricted) && c.strings == old,
          "entry budget rollback");
    restricted = limits;
    restricted.max_host_bytes = 4;
    check(!load(&c, minimal, error, sizeof(error), restricted) && c.strings == old,
          "host memory budget rollback");
    check(load(&c, minimal, error, sizeof(error)) && !c.resource_count && !c.actor_count &&
              c.building_count == 1 && c.start_count == 1 && c.starts[0].building == 0,
          "transactional replacement with smaller content", error);
    content_destroy(&c);
    namespace assets = veingine::assets;
    auto *server = assets::asset_server_create(
        {nullptr, 4, 1, 2, 1, 128, limits.max_source_bytes, limits.max_host_bytes * 2, 256});
    assets::AssetTypeId type{};
    assets::AssetHandle handle{};
    assets::AssetInfo info{};
    check(server &&
              assets::asset_register(server, content_asset_loader(&limits), &type) == assets::ASSET_OK &&
              assets::asset_type_matches(server, type, content_asset_type_tag()) &&
              assets::asset_request_memory(server, type, "match.lua", 0, generated, sizeof(generated) - 1,
                                           &handle) == assets::ASSET_OK,
          "actual content AssetServer request");
    check(veinbash_test::wait_asset(server, handle, &info, 5000), "memory content completion");
    const auto *resident = assets::asset_get(server, assets::TypedAssetHandle<Content>{handle, type});
    check(resident && resident->actor_count == 130 && resident->start_count == 130 &&
              assets::asset_stats(server).payload_bytes >= resident->allocated_bytes,
          "arena-owned Lua content published by worker");
    // Bad Lua reload must keep the original immutable arena and revision.
    resident = nullptr;
    const char malformed[] = "return {}";
    check(assets::asset_reload_memory(server, handle, malformed, sizeof(malformed) - 1) == assets::ASSET_OK,
          "queue malformed content reload");
    check(veinbash_test::wait_asset(server, handle, &info, 5000), "failed reload completion");
    resident = assets::asset_get(server, assets::TypedAssetHandle<Content>{handle, type});
    check(resident && resident->actor_count == 130 &&
              assets::asset_info(server, handle, &info) == assets::ASSET_OK && info.revision == 1 &&
              info.error.status == assets::ASSET_DECODE,
          "failed reload preserved content revision");
    resident = nullptr;
    check(assets::asset_release(server, handle) == assets::ASSET_OK &&
              !assets::asset_stats(server).payload_bytes,
          "all resident definition allocations reclaimed with final lease");
    assets::asset_server_destroy(server);

    // Disk integration with real native geometry at the path referred to by
    // this fixture. Content itself validates keys; the resource server resolves
    // the actual file separately, never from inside the Lua decode callback.
    char directory[] = "/tmp/veinbash-disk-fixture-XXXXXX";
    check(mkdtemp(directory), "disk fixture root");
    const int root = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    check(root >= 0, "disk fixture descriptor");
    const int lua_file = openat(root, "match.lua", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    check(lua_file >= 0 && write(lua_file, minimal, sizeof(minimal) - 1) == ssize_t(sizeof(minimal) - 1) &&
              close(lua_file) == 0,
          "disk scenario file");
    const assets::MeshVertex vertices[]{{{0, 0, 0}, {1, 1, 1}, {0, 1, 0}},
                                        {{0, 0, 1}, {1, 1, 1}, {0, 1, 0}},
                                        {{1, 0, 0}, {1, 1, 1}, {0, 1, 0}}};
    uint8_t bytes[16 + sizeof(vertices)]{};
    check(assets::mesh_asset_encode(bytes, sizeof(bytes), vertices, 3, 1, nullptr, 0, false),
          "native fixture geometry");
    const int mesh_file = openat(root, "hall.mesh", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    check(mesh_file >= 0 && write(mesh_file, bytes, sizeof(bytes)) == ssize_t(sizeof(bytes)) &&
              close(mesh_file) == 0,
          "disk native mesh file");
    server = assets::asset_server_create(
        {directory, 4, 2, 2, 1, 128, limits.max_source_bytes, limits.max_host_bytes * 2, 256});
    assets::AssetTypeId mesh_type{};
    check(server &&
              assets::asset_register(server, content_asset_loader(&limits), &type) == assets::ASSET_OK &&
              assets::asset_register(server, assets::mesh_source_loader(true), &mesh_type) ==
                  assets::ASSET_OK &&
              assets::asset_request(server, type, "match.lua", 0, &handle) == assets::ASSET_OK,
          "confined disk content request");
    check(veinbash_test::wait_asset(server, handle, &info, 5000), "disk content completion");
    resident = assets::asset_get(server, assets::TypedAssetHandle<Content>{handle, type});
    check(resident && resident->start_count == 1 && resident->building_count == 1, "disk content ready");
    // Copy the path as needed before any pump; request consumes the path
    // immediately. Never retain a raw payload pointer through publication.
    assets::AssetHandle mesh_handle{};
    check(assets::asset_request(server, mesh_type, prefab_mesh(*resident->buildings[resident->starts[0].building]), 0,
                                &mesh_handle) == assets::ASSET_OK,
          "actual referenced mesh request");
    resident = nullptr;
    check(veinbash_test::wait_asset(server, mesh_handle, &info, 5000), "disk mesh completion");
    const auto *mesh =
        assets::asset_get(server, assets::TypedAssetHandle<assets::MeshData>{mesh_handle, mesh_type});
    check(mesh && mesh->count == 3 && mesh->bounds_max[0] == 1 && mesh->bounds_max[2] == 1,
          "actual fixture geometry ready");
    check(assets::asset_release(server, mesh_handle) == assets::ASSET_OK &&
              assets::asset_release(server, handle) == assets::ASSET_OK &&
              !assets::asset_stats(server).payload_bytes,
          "disk fixture resources released");
    check(mkfifoat(root, "blocked.lua", 0600) == 0 &&
              assets::asset_request(server, type, "blocked.lua", 0, &handle) == assets::ASSET_OK,
          "FIFO request queued");
    check(veinbash_test::wait_asset(server, handle, &info, 5000), "FIFO completion");
    check(!assets::asset_stats(server).pending && !assets::asset_get(server, handle, type) &&
              assets::asset_info(server, handle, &info) == assets::ASSET_OK &&
              info.error.status == assets::ASSET_IO &&
              assets::asset_release(server, handle) == assets::ASSET_OK,
          "FIFO rejected without blocking");
    assets::asset_server_destroy(server);
    check(unlinkat(root, "blocked.lua", 0) == 0, "FIFO fixture cleanup");
    check(unlinkat(root, "match.lua", 0) == 0 && unlinkat(root, "hall.mesh", 0) == 0 && close(root) == 0 &&
              rmdir(directory) == 0,
          "disk fixture cleanup");
    if (argc == 3) {
        server = assets::asset_server_create(
            {argv[1], 2, 1, 1, 1, 128, limits.max_source_bytes, limits.max_host_bytes * 2, 256});
        check(server &&
                  assets::asset_register(server, content_asset_loader(&limits), &type) == assets::ASSET_OK &&
                  assets::asset_request(server, type, argv[2], 0, &handle) == assets::ASSET_OK &&
                  veinbash_test::wait_asset(server, handle, &info, 5000) && info.state == assets::ASSET_READY,
              "shipped fixture through confined AssetServer");
        resident = assets::asset_get(server, assets::TypedAssetHandle<Content>{handle, type});
        check(resident && resident->start_count > 0, "fixture defines start candidates");
        resident = nullptr;
        check(assets::asset_release(server, handle) == assets::ASSET_OK, "fixture release");
        assets::asset_server_destroy(server);
    }
    check(!c.strings && !c.allocated_bytes && !c.start_count, "content release");
    puts("Veinbash content: dynamic Lua definitions, sorted references, bounds, limits and rollback passed");
}
