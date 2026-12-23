#include "simulation/match/match.hpp"
#include "client/render/impact_fx.hpp"
#include "client/assets/startup.hpp"
#include "content/content.hpp"
#include "content/lua_read.hpp"
#include "simulation/world/map.hpp"
#include "veingine/script/native.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace r3=renderer3d;
namespace {
using lua_read::require;
using lua_read::real;
using lua_read::integer;
using lua_read::array;
using lua_read::string;
constexpr size_t source_limit=64*1024;
constexpr float tau=6.283185307179586f;
struct Range {float lo,hi;};
struct Style {
    uint32_t count,tile_first,tile_count;
    Range life,speed,rise,size;
    float aspect,gravity,drag,growth,spin,opacity,fade_in;
    float colour[3];
};
struct Effect {char resource[128];float height,radius;const Style *styles;uint32_t count;};
struct Definition {char atlas[256];uint32_t capacity,columns,rows;const Effect *effects;uint32_t count;};
struct Parse {assets::AssetArena *arena;Definition *def;bool assigned;};
Range range(lua_State *l,int t,const char *name,float low,float high){
    require(l,array(l,t,name,2)==2,name);
    lua_rawgeti(l,-1,1);const double a=lua_tonumber(l,-1);
    require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(a)&&a>=low&&a<=high,name);lua_pop(l,1);
    lua_rawgeti(l,-1,2);const double b=lua_tonumber(l,-1);
    require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(b)&&b>=a&&b<=high,name);lua_pop(l,2);
    return {float(a),float(b)};
}
template<typename T>T *allocate(lua_State *l,Parse &p,uint32_t n){
    require(l,n&&size_t(n)<=SIZE_MAX/sizeof(T),"impact FX allocation");
    auto *v=static_cast<T *>(assets::asset_allocate(p.arena,size_t(n)*sizeof(T),alignof(T)));
    require(l,v!=nullptr,"impact FX budget");return v;
}
int parse(lua_State *l){
    auto &p=*static_cast<Parse *>(script::script_native_context(l));
    require(l,!p.assigned&&lua_istable(l,1)&&lua_gettop(l)==1,"one impact_fx definition required");
    auto &d=*p.def;const char *const keys[]{"atlas","capacity","columns","rows","effects"};lua_read::keys(l,1,keys);
    string(l,1,"atlas",d.atlas,sizeof(d.atlas));
    d.capacity=uint32_t(integer(l,1,"capacity",1,65536)); // explicit bounded renderer memory cap
    d.columns=uint32_t(integer(l,1,"columns",1,512));d.rows=uint32_t(integer(l,1,"rows",1,512));
    const uint32_t tiles=d.columns*d.rows;
    d.count=array(l,1,"effects",lua_read::max_array_size<Effect>());
    auto *effects=allocate<Effect>(l,p,d.count);d.effects=effects;
    for(uint32_t i=0;i<d.count;++i){
        lua_rawgeti(l,-1,int(i+1));const int at=lua_gettop(l);auto &e=effects[i];e={};
        const char *const names[]{"resource","height","radius","styles"};lua_read::keys(l,at,names);
        string(l,at,"resource",e.resource,sizeof(e.resource));
        e.height=real(l,at,"height",0,10);e.radius=real(l,at,"radius",0,10);
        e.count=array(l,at,"styles",lua_read::max_array_size<Style>());
        auto *styles=allocate<Style>(l,p,e.count);e.styles=styles;uint32_t total=0;
        for(uint32_t j=0;j<e.count;++j){
            lua_rawgeti(l,-1,int(j+1));const int st=lua_gettop(l);auto &s=styles[j];s={};
            const char *const allowed[]{"count","tile_first","tile_count","life","speed","rise","size","aspect","gravity","drag","growth","spin","opacity","fade_in","colour"};
            lua_read::keys(l,st,allowed);
            s.count=uint32_t(integer(l,st,"count",1,d.capacity));require(l,s.count<=d.capacity-total,"burst over capacity");total+=s.count;
            s.tile_first=uint32_t(integer(l,st,"tile_first",1,tiles)-1);
            s.tile_count=uint32_t(integer(l,st,"tile_count",1,tiles-s.tile_first));
            s.life=range(l,st,"life",.01f,10);s.speed=range(l,st,"speed",0,25);
            s.rise=range(l,st,"rise",-25,25);s.size=range(l,st,"size",.005f,5);
            s.aspect=real(l,st,"aspect",.05f,10);s.gravity=real(l,st,"gravity",-30,30);
            s.drag=real(l,st,"drag",0,20);s.growth=real(l,st,"growth",0,10);
            s.spin=real(l,st,"spin",0,100);s.opacity=real(l,st,"opacity",0,1);
            s.fade_in=real(l,st,"fade_in",0,.5f);lua_read::rgb(l,st,"colour",s.colour,4);
            lua_pop(l,1);
        }
        lua_pop(l,2);
    }
    lua_pop(l,1);p.assigned=true;return 0;
}
assets::AssetError decode(const assets::AssetInput &in,assets::AssetArena *arena,void *,void **out){
    if(!in.bytes||!in.size||in.size>source_limit||!arena||!out)return {assets::ASSET_DECODE,0};
    auto *def=static_cast<Definition *>(assets::asset_allocate(arena,sizeof(Definition),alignof(Definition)));
    if(!def)return {assets::asset_allocation_status(arena),0};
    *def={};Parse p{arena,def,false};char error[256]{};
    auto *vm=script::script_create({2*1024*1024,source_limit,100000},error,sizeof(error));
    const bool ok=vm&&script::script_register(vm,nullptr,"impact_fx",parse,&p,error,sizeof(error))==script::SCRIPT_OK&&
        script::script_load(vm,in.path,reinterpret_cast<const char *>(in.bytes),in.size,error,sizeof(error))==script::SCRIPT_OK&&p.assigned;
    script::script_destroy(vm);
    if(!ok){fprintf(stderr,"Impact FX config: %s\n",error);return {assets::ASSET_DECODE,0};}
    *out=def;return {assets::ASSET_OK,0};
}
uint32_t hash(uint32_t x){x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;return x^(x>>16);}
float random(uint32_t &seed){seed=hash(seed+0x9e3779b9u);return float(seed&0xffffffu)/16777216.f;}
float pick(Range r,uint32_t &seed){return r.lo+(r.hi-r.lo)*random(seed);}
float smooth(float x){x=fmaxf(0,fminf(1,x));return x*x*(3-2*x);}
struct Particle {
    scene::Vec3 origin,velocity;
    const Style *style;
    float age,life,size,angle,spin;
    uint32_t tile;
};
}
struct ClientImpactFx {
    assets::AssetServer *server;
    assets::AssetHandle definition_handle,atlas_handle;
    const Definition *definition;
    const graphics::Texture *atlas;
    const World *world;const Logistics *logistics;
    const Effect **mapping;
    Particle *particles;
    r3::ParticleSprite *sprites;
    r3::ParticlePass *pass;
    uint64_t last_tick;
    uint32_t count;
    ImpactFxStats stats;
};
bool client_impact_fx_load(ClientImpactFx **out,assets::AssetServer *server,assets::AssetTypeId srgb_type,
                           const char *config,graphics::RenderError *error){
    if(!out||*out||!server||!config)return false;
    auto *fx=static_cast<ClientImpactFx *>(calloc(1,sizeof(ClientImpactFx)));if(!fx)return false;
    *out=fx;fx->server=server;assets::AssetTypeId type{};
    if(assets::asset_register(server,{decode,nullptr,nullptr,nullptr},&type)!=assets::ASSET_OK||
       !request_ready(server,type,config,&fx->definition_handle))return false;
    const auto *definition=static_cast<const Definition *>(assets::asset_get(server,fx->definition_handle,type));
    if(!definition||!assets::asset_type_matches(server,srgb_type,graphics::texture_asset_type_tag()))return false;
    char path[sizeof(Definition::atlas)]{};memcpy(path,definition->atlas,sizeof(path));
    definition=nullptr;
    if(!request_ready(server,srgb_type,path,&fx->atlas_handle))return false;
    // Reacquire both immutable leases after the final startup pump.
    fx->definition=static_cast<const Definition *>(assets::asset_get(server,fx->definition_handle,type));
    fx->atlas=static_cast<const graphics::Texture *>(assets::asset_get(server,fx->atlas_handle,srgb_type));
    if(!fx->definition||!fx->atlas)return false;
    const auto &d=*fx->definition;
    if(!fx->atlas||fx->atlas->width<int(d.columns)||fx->atlas->height<int(d.rows)||
       uint32_t(fx->atlas->width)%d.columns||uint32_t(fx->atlas->height)%d.rows)return false;
    fx->particles=static_cast<Particle *>(malloc(size_t(d.capacity)*sizeof(Particle)));
    fx->sprites=static_cast<r3::ParticleSprite *>(malloc(size_t(d.capacity)*sizeof(r3::ParticleSprite)));
    fx->pass=r3::particle_pass_create(d.capacity,error);
    return fx->particles&&fx->sprites&&fx->pass;
}
bool client_impact_fx_attach(ClientImpactFx *fx,const World *world,const Logistics *logistics){
    if(!fx||!fx->definition||!world||!world->ecs||!world->content||!logistics||fx->world)return false;
    const uint32_t n=world->content->resource_count;
    if(!n||size_t(n)>SIZE_MAX/sizeof(Effect *))return false;
    fx->mapping=static_cast<const Effect **>(calloc(n,sizeof(Effect *)));if(!fx->mapping)return false;
    for(uint32_t i=0;i<fx->definition->count;++i){
        const auto &e=fx->definition->effects[i];uint32_t resource{};
        if(!content_find_resource(*world->content,e.resource,&resource)||resource>=n||fx->mapping[resource]){
            fprintf(stderr,"Unknown or repeated impact FX resource: %s\n",e.resource);return false;}
        fx->mapping[resource]=&e;
    }
    fx->world=world;fx->logistics=logistics;return true;
}
bool client_impact_fx_tick(ClientImpactFx *fx,uint64_t dt,ImpactVisible visible,void *context,const MatchRuntime *match){
    if(!fx||!fx->world||!fx->logistics||!dt)return false;
    const uint64_t tick=logistics_tick_id(fx->logistics);
    if(!tick||tick==fx->last_tick)return true;
    fx->last_tick=tick;
    uint32_t alive=0;const float delta=float(double(dt)*1e-9);
    for(uint32_t i=0;i<fx->count;++i){
        auto p=fx->particles[i];p.age+=delta;
        if(p.age<p.life)fx->particles[alive++]=p;
    }
    fx->count=alive;
    const auto &w=*fx->world;
    auto emit_committed=[&](ecs::EcsEntity entity,scene::Vec3 pos){
        LogisticsTask task{};
        if(!match_observed_logistics(match,fx->logistics,entity,&task)||task.commit.kind!=LOGISTICS_COMMIT_EXTRACT||
           task.commit.tick!=tick||!task.commit.amount||task.resource>=w.content->resource_count)return true;
        const auto *effect=fx->mapping[task.resource];if(!effect)return true;
        const auto *source=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,task.deposit,w.scene.local));
        if(!source)return true; // no authoritative position: do not invent a burst
        const auto base=source->translation;
        float dx=pos.x-base.x,dz=pos.z-base.z;const float distance=hypotf(dx,dz);
        if(!isfinite(distance))return false;
        if(distance>0){dx/=distance;dz/=distance;}else{dx=0;dz=1;}
        const float radius=fminf(distance,effect->radius);
        const scene::Vec3 origin{base.x+radius*dx,base.y+effect->height,base.z+radius*dz};
        if(visible&&(!visible(context,base.x,base.z)||!visible(context,origin.x,origin.z)))return true;
        ++fx->stats.events;
        uint32_t seed=hash(uint32_t(tick)^uint32_t(tick>>32)^hash(entity.index)^hash(entity.generation));
        const float heading=atan2f(dz,dx);
        for(uint32_t j=0;j<effect->count;++j){
            const auto &s=effect->styles[j];
            for(uint32_t k=0;k<s.count;++k){
                if(fx->count==fx->definition->capacity){++fx->stats.dropped;continue;}
                // Impact debris spreads primarily out from the contact
                // face; different authored styles supply dust and chips.
                const float a=heading+(random(seed)-.5f)*tau*.78f;
                const float speed=pick(s.speed,seed);
                Particle p{};p.style=&s;p.origin=origin;
                p.velocity={cosf(a)*speed,pick(s.rise,seed),sinf(a)*speed};
                p.life=pick(s.life,seed);p.size=pick(s.size,seed);p.angle=tau*random(seed);
                p.spin=(2*random(seed)-1)*s.spin;
                p.tile=s.tile_first+uint32_t(random(seed)*s.tile_count);
                fx->particles[fx->count++]=p;++fx->stats.emitted;
            }
        }
        return true;
    };
    if(match){
        if(&match->world!=fx->world)return false;
        for(uint32_t i=0;i<match->frame_count;++i){
            const auto entity=match->frames[i].actor;
            const auto *pos=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,entity,w.scene.local));
            if(pos&&!emit_committed(entity,pos->translation))return false;
        }
    }else{
        const ecs::EcsComponent ids[]{w.scene.local,w.motion};ecs::EcsQuery query{};ecs::EcsBatch b{};ecs::EcsStatus status{};
        if(ecs::ecs_query_begin(w.ecs,{ids,2},{&w.corpse,1},&query)!=ecs::ECS_OK)return false;
        while((status=ecs::ecs_query_next(&query,&b))==ecs::ECS_OK){
            size_t stride{};const auto *pos=static_cast<const scene::Transform *>(ecs::ecs_batch_column_const(&b,w.scene.local,&stride));
            if(!pos||stride!=sizeof(scene::Transform))return false;
            for(uint32_t i=0;i<b.count;++i)if(world_alive(w,b.entities[i])&&!emit_committed(b.entities[i],pos[i].translation))return false;
        }
        if(status!=ecs::ECS_END)return false;
    }
    fx->stats.live=fx->count;
    return true;
}
bool client_impact_fx_draw(ClientImpactFx *fx,const r3::Matrix4 &vp,const r3::View3D &view,
                           const float lighting[3],graphics::RenderError *error,ImpactVisible visible,void *context){
    if(!fx||!fx->world||!lighting)return false;
    for(unsigned i=0;i<3;++i)if(!isfinite(lighting[i])||lighting[i]<0)return false;
    uint32_t count=0;const auto &d=*fx->definition;
    const float inset_x=.5f/fx->atlas->width,inset_y=.5f/fx->atlas->height;
    for(uint32_t i=0;i<fx->count;++i){
        const auto &p=fx->particles[i];const auto &s=*p.style;const float t=p.age/p.life;
        const float travel=s.drag>0?-expm1f(-s.drag*p.age)/s.drag:p.age;
        const r3::Vec3 center{p.origin.x+p.velocity.x*travel,p.origin.y+p.velocity.y*travel-.5f*s.gravity*p.age*p.age,
                              p.origin.z+p.velocity.z*travel};
        if(visible&&(!visible(context,p.origin.x,p.origin.z)||!visible(context,center.x,center.z)))continue;
        float ground{};
        if(!map_sample(fx->world->map,center.x,center.z,&ground)||center.y<=ground)continue;
        const float fade=(s.fade_in>0?smooth(t/s.fade_in):1.f)*(1-smooth((t-.35f)/.65f));
        const float size=p.size*(1+s.growth*t);
        const uint32_t col=p.tile%d.columns,row=p.tile/d.columns;
        auto &v=fx->sprites[count];v.center=center;v.width=size;v.height=size*s.aspect;v.rotation=p.angle+p.spin*p.age;
        v.uv[0]=float(col)/d.columns+inset_x;v.uv[1]=float(row)/d.rows+inset_y;
        v.uv[2]=float(col+1)/d.columns-inset_x;v.uv[3]=float(row+1)/d.rows-inset_y;
        for(unsigned j=0;j<3;++j)v.color[j]=s.colour[j]*lighting[j];
        v.color[3]=s.opacity*fade;
        if(v.color[3]>0)++count;
    }
    const bool ok=r3::particle_pass_draw(fx->pass,*fx->atlas,view,vp,fx->sprites,count,error);
    fx->stats.submitted=r3::particle_pass_submitted(fx->pass);return ok;
}
ImpactFxStats client_impact_fx_stats(const ClientImpactFx *fx){return fx?fx->stats:ImpactFxStats{};}
bool client_impact_fx_resource_defined(const ClientImpactFx *fx,uint32_t resource){
    return fx&&fx->world&&fx->mapping&&resource<fx->world->content->resource_count&&fx->mapping[resource];
}
void client_impact_fx_destroy(ClientImpactFx *fx){
    if(!fx)return;
    r3::particle_pass_destroy(fx->pass);free(fx->mapping);free(fx->particles);free(fx->sprites);free(fx);
}
} // namespace veingine::examples::veinbash
