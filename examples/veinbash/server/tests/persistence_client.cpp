#include "assets.hpp"
#include "remote_client.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/loop/clock.hpp"
#include "content/map_seed.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace s=v::server;
namespace e=veingine::ecs;
namespace l=veingine::loop;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Dedicated persistence: %s\n",label);exit(1);}}
uint64_t now(){uint64_t ns{};require(l::loop_monotonic_now(nullptr,&ns),"monotonic");return ns/1000000;}
void step(s::RemoteClient *c){require(s::remote_tick(c,now()),"real remote poll");uint64_t ns{};require(l::loop_monotonic_now(nullptr,&ns)&&l::loop_sleep_until(nullptr,ns+1000000),"poll sleep");}
template<class F> void until(s::RemoteClient *c,F ready,const char *message){
    const auto deadline=now()+12000;while(!ready()&&now()<deadline)step(c);require(ready(),message);
}
s::Options opts(const char *root,const char *checkpoint=nullptr){s::Options o{};o.root=root;o.catalog="session_catalog.lua";o.map="persistence_fixture";o.load_save=checkpoint;return o;}
s::RemoteClient *connect(const s::MatchSession &state,uint16_t port){
    auto *c=s::remote_open(port,{state.authority_fingerprint,30,100,2},now());require(c,"open real TCP client");
    until(c,[&](){return s::remote_projection(c)!=nullptr;},"actual snapshot");
    require(!strcmp(s::remote_player(c),state.match->players[0].id),"assigned actual seat");return c;
}
void reconciled(s::RemoteClient *c,uint64_t seq){
    until(c,[&](){return s::remote_order_result(c,seq).state==s::RemoteOrderState::reconciled;},"actual command reconciled");
}
uint64_t home(const s::Projection &p){
    for(uint32_t i=0;i<p.count;++i)if(p.current[i].owned&&p.current[i].building&&p.current[i].finished&&p.current[i].has_stock)return p.current[i].id;
    return 0;
}
uint64_t actor(const s::Projection &p){
    for(uint32_t i=0;i<p.count;++i)if(p.current[i].owned&&p.current[i].movable)return p.current[i].id;
    return 0;
}
uint64_t delivered(const s::Projection &p,uint64_t id){
    const auto *r=s::projection_find(p,id);return r&&r->owned&&r->has_stock?r->stock.units:0;
}
struct Native {uint64_t tick{},hq{},worker{},deposit{},stock{},carried{},remaining{};bool active{};};
Native inspect(const s::MatchSession &s){
    const auto &m=*s.match;const auto owner=m.players[0].entity;const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m.world.ecs,owner,m.world.player));
    require(player&&player->headquarters_placed&&player->headquarters.generation,"restored actual founded HQ");
    const auto &world=m.world;e::EcsQuery query{};e::EcsBatch batch{};e::EcsEntity worker{};e::EcsStatus status{};
    require(e::ecs_query_begin(world.ecs,{&world.motion,1},{},&query)==e::ECS_OK,"restored live actors query");
    while((status=e::ecs_query_next(&query,&batch))==e::ECS_OK)for(uint32_t i=0;i<batch.count;++i)
        if(v::world_owner(world,batch.entities[i])==owner){require(!worker.generation,"one actor fixture");worker=batch.entities[i];}
    require(status==e::ECS_END&&worker.generation&&m.economy.deposit_count==1&&!m.initial_count,"no startup re-spawn in restore");
    const auto source=v::logistics_deposit_entity(m.logistics,0);const auto *ledger=v::logistics_inventory(m.logistics);
    Native out{};out.tick=m.tick;out.hq=v::world_identity(world,player->headquarters);out.worker=v::world_identity(world,worker);out.deposit=v::world_identity(world,source);
    uint32_t resource{};require(v::content_find_resource(*world.content,"timber",&resource)&&out.hq&&out.worker&&out.deposit&&
        v::inventory_quantity(ledger,player->headquarters,resource,&out.stock)&&v::inventory_quantity(ledger,worker,resource,&out.carried)&&
        v::inventory_deposit_remaining(ledger,source,&out.remaining),"actual finite saved stock");
    const auto capacity=m.economy.deposits[0].quantity;
    require(out.stock+out.carried+out.remaining==capacity,"exact commodity conservation");
    v::OrderView view{};v::LogisticsTask task{};
    out.active=v::orders_view(m.orders,worker,&view)&&view.active&&view.kind==v::ORDER_GATHER&&
        v::logistics_task(m.logistics,worker,&task)&&task.phase!=v::LOGISTICS_COMPLETE&&task.phase!=v::LOGISTICS_PAUSED;
    return out;
}
void initial(s::MatchSession &state,uint16_t port){
    auto *c=connect(state,port);const auto &start=*state.match->players[0].start;
    v::PortablePlacementRequest placement{};strcpy(placement.key,v::immediate_key(v::IMMEDIATE_FOUND));
    strcpy(placement.prefab,state.match->world.content->buildings[start.building]->id);placement.x=start.x;placement.z=start.z;
    uint64_t seq{};require(s::remote_place(c,placement,&seq),"native HQ request");reconciled(c,seq);
    const auto *projection=s::remote_projection(c);const auto hq=home(*projection),worker=actor(*projection);
    require(hq&&worker&&projection->deposit_count==1&&!delivered(*projection,hq),"actual empty founded HQ");
    v::PortableOrderRequest gather{};strcpy(gather.key,v::order_key(v::ORDER_GATHER));gather.actor=worker;gather.source=projection->deposits[0].id;gather.target=hq;
    require(s::remote_order(c,gather,&seq),"typed Gather on visible finite deposit");reconciled(c,seq);
    until(c,[&](){return delivered(*s::remote_projection(c),hq)>0;},"actual physical timber delivered before first process stop");
    const auto quantity=delivered(*s::remote_projection(c),hq);require(quantity<state.match->economy.deposits[0].quantity,"some source remains");
    printf("Actual dedicated TCP: founded=%llu gather=%llu stock=%llu tick=%llu\n",(unsigned long long)hq,
        (unsigned long long)worker,(unsigned long long)quantity,(unsigned long long)s::remote_projection(c)->tick);s::remote_close(c);
}
void resume(s::MatchSession &state,uint16_t port){
    const auto expected=inspect(state);require(expected.active&&expected.stock>0&&expected.remaining>0,"save captures active physical gather");
    auto *c=connect(state,port);const auto *p=s::remote_projection(c);
    require(p->tick>=expected.tick&&home(*p)==expected.hq&&actor(*p)==expected.worker&&s::projection_find_deposit(*p,expected.deposit)&&
        delivered(*p,expected.hq)>=expected.stock,"actual restarted dedicated stable IDs and saved tick/stock");
    // No new remote Gather command. Actual server resumes its saved work.
    until(c,[&](){return delivered(*s::remote_projection(c),expected.hq)>expected.stock;},"saved active gather continues on real restarted authority");
    printf("Actual restarted TCP: initial tick=%llu stock=%llu continued stock=%llu without new order\n",
        (unsigned long long)expected.tick,(unsigned long long)expected.stock,(unsigned long long)delivered(*s::remote_projection(c),expected.hq));s::remote_close(c);
}
}
int main(int argc,char **argv){
    require(argc>=4,"mode root port/checkpoint");volatile sig_atomic_t stop{};s::MatchSession first{};
    const char *mode=argv[1],*root=argv[2];
    if(!strcmp(mode,"verify")){
        require(argc==5&&s::session_open(&first,opts(root,argv[3]),&stop),"first actual operator save");
        s::MatchSession second{};require(s::session_open(&second,opts(root,argv[4]),&stop),"second actual operator save");
        const auto a=inspect(first),b=inspect(second);
        require(b.tick>a.tick&&b.stock>a.stock&&a.hq==b.hq&&a.worker==b.worker&&a.deposit==b.deposit&&b.remaining<a.remaining,"two checkpoints retain stable IDs/tick/conservation");
        s::session_close(&second);s::session_close(&first);puts("Actual restarted operator saves: stable identity, stock and remaining source conservation PASS");return 0;
    }
    const bool restoring=!strcmp(mode,"resume");uint32_t port{};
    require((restoring?argc==5:argc==4&&!strcmp(mode,"initial"))&&v::parse_map_seed(argv[3],&port)&&port&&port<=UINT16_MAX,"valid port/mode");
    require(s::session_open(&first,opts(root,restoring?argv[4]:nullptr),&stop),"exact matching native source leases");
    if(restoring)resume(first,uint16_t(port));else initial(first,uint16_t(port));
    s::session_close(&first);return 0;
}
