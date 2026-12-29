#include "veingine/net/prediction.hpp"
#include "veingine/session/replication.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
namespace n=veingine::net;
namespace t=veingine::session;
namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Authoritative prediction: %s\n",label);exit(1);}}
uint64_t now(){
    timespec stamp{};require(clock_gettime(CLOCK_MONOTONIC,&stamp)==0,"clock");
    return uint64_t(stamp.tv_sec)*1000+uint64_t(stamp.tv_nsec)/1000000;
}
struct Command {uint64_t seq;int32_t delta;};
struct Authority {uint64_t acknowledged;int32_t position;};
constexpr uint16_t channel=4,assign_type=1,input_type=2,snapshot_type=3;
constexpr uint64_t identity_base=101;
bool command_valid(const void *p){const auto &c=*static_cast<const Command *>(p);return c.seq&&c.delta>=-2&&c.delta<=2;}
bool authority_valid(const void *p){const auto &a=*static_cast<const Authority *>(p);return a.position>=-1000&&a.position<=1000;}
constexpr s::Property command_fields[]{
    {"seq","Sequence",s::PropertyType::u64,offsetof(Command,seq),0},
    {"delta","Input",s::PropertyType::i32,offsetof(Command,delta),0}};
constexpr s::Schema command_schema{"test.local_command","Local input",command_fields,nullptr,{sizeof(Command),alignof(Command),e::ECS_SPARSE},2,false,command_valid};
constexpr s::Property authority_fields[]{
    {"ack","Acknowledged input",s::PropertyType::u64,offsetof(Authority,acknowledged),0},
    {"position","Position",s::PropertyType::i32,offsetof(Authority,position),0}};
constexpr s::Schema authority_schema{"test.authority","Authoritative",authority_fields,nullptr,{sizeof(Authority),alignof(Authority),e::ECS_SPARSE},2,false,authority_valid};
constexpr s::Schema authority_table{"test.authority","Authoritative",authority_fields,nullptr,{sizeof(Authority),alignof(Authority),e::ECS_ARCHETYPE},2,false,authority_valid};
bool equal(t::NetPeerId a,t::NetPeerId b){return a.slot==b.slot&&a.generation==b.generation;}
bool visible(uint64_t id,e::EcsEntity,void *user){return id==*static_cast<const uint64_t *>(user);}
bool decode_command(const void *data,size_t bytes,Command *out){
    return s::schema_wire_decode(command_schema,data,bytes,out)&&s::schema_value_valid(command_schema,out);
}
bool client_step(void *candidate,const void *input,size_t bytes,uint64_t seq,void *){
    Command c{};if(!decode_command(input,bytes,&c)||c.seq!=seq)return false;
    auto &position=*static_cast<int32_t *>(candidate);
    const int64_t next=int64_t(position)+c.delta;if(next<-1000||next>1000)return false;
    position=int32_t(next);return true;
}
e::EcsEntity spawn(e::EcsWorld *w,e::EcsComponent identity,e::EcsComponent value,uint64_t id,Authority initial){
    e::EcsEntity out{};const n::NetworkIdentity stable{id};
    require(e::ecs_spawn(w,{&identity,1},&out)==e::ECS_OK&&e::ecs_set(w,out,identity,&stable)==e::ECS_OK&&
            e::ecs_add(w,out,value,&initial)==e::ECS_OK,"ECS spawn");
    return out;
}
struct Scenario {uint32_t players,commands;size_t tx_bytes;uint64_t delayed_poll_ms;bool reconnect;};
constexpr uint32_t command_budget=32,player_budget=64;
struct Assignment {uint64_t identity;int32_t position;};
constexpr s::Property assignment_fields[]{
    {"id","Assigned identity",s::PropertyType::u64,offsetof(Assignment,identity),0},
    {"position","Authoritative start",s::PropertyType::i32,offsetof(Assignment,position),0}};
constexpr s::Schema assignment_schema{"test.local_assignment","Assignment",assignment_fields,nullptr,{sizeof(Assignment),alignof(Assignment),e::ECS_SPARSE},2,false};
struct Client {
    t::NetClient net{};t::NetPeerId authority{},previous_authority{};
    e::EcsWorld *world{};e::EcsComponent identity{},authoritative{},predicted{};
    e::EcsEntity owned{},hidden{};
    n::Replicator *replica{};n::PredictionHistory *history{};
    uint64_t id{},send_ms[command_budget]{},max_latency{},received_bytes{},began{},resume_at{};
    uint32_t acks{},sent_count{},negative_sent{},backpressure{};
    int32_t scratch{},direction{},base{};
    uint8_t first[12]{};
};
struct Owner {t::NetPeerId peer{};e::EcsEntity entity{};uint64_t id{};};
int32_t *position(Client &c){return static_cast<int32_t *>(e::ecs_get(c.world,c.owned,c.predicted));}
n::PredictionBuffers buffers(Client &c){return {position(c),&c.scratch,sizeof(int32_t),sizeof(c.scratch)};}
void flush_commands(Client &c,const Scenario &scenario){
    while(c.sent_count<scenario.commands){
        const auto seq=uint64_t(c.sent_count)+1;const void *input{};size_t bytes{};
        require(n::prediction_input(c.history,seq,&input,&bytes)&&bytes==sizeof(c.first),"exact unsent history retry");
        const auto result=t::net_client_send(&c.net,channel,input_type,input,bytes);
        if(result.status==n::net_backpressure){++c.backpressure;return;}
        require(result.status==n::net_ok,"actual client queue");
        c.send_ms[c.sent_count++]=now();
    }
    while(c.negative_sent<2){
        const size_t bytes=sizeof(c.first)-(c.negative_sent==0?1u:0u);
        const auto result=t::net_client_send(&c.net,channel,input_type,c.first,bytes);
        if(result.status==n::net_backpressure){++c.backpressure;return;}
        require(result.status==n::net_ok,"negative local inputs queued");
        ++c.negative_sent;
    }
}
void prepare_commands(Client &c,const Scenario &scenario,uint64_t delay){
    c.began=now();
    for(uint64_t seq=1;seq<=scenario.commands;++seq){
        const Command command{seq,2*c.direction};uint8_t wire[12]{};
        require(s::schema_wire_encode(command_schema,&command,wire,sizeof(wire)),"canonical bounded input");
        require(n::prediction_push(c.history,seq,wire,sizeof(wire),buffers(c),client_step)==n::PREDICTION_OK,"predict local input");
        if(seq==1)memcpy(c.first,wire,sizeof(wire));
    }
    require(*position(c)==c.base+int32_t(2*scenario.commands)*c.direction,"local pre-ack state");
    flush_commands(c,scenario);
    c.resume_at=now()+delay; // actual application polling pause, not network jitter simulation
}
void create_replica(Client &c,const Scenario &scenario){
    const s::ComponentBinding binding{&authority_table,c.authoritative};
    c.replica=n::replica_create(c.world,c.identity,&binding,1,{8,8,256,256});
    if(!c.history)c.history=n::prediction_create({scenario.commands,12,sizeof(int32_t),alignof(int32_t),4096});
    require(c.replica&&c.history,"bounded per-peer replica and prediction history");
}
void setup_assignment(Client &c,const Assignment &a,const Scenario &scenario,uint64_t delay){
    require(!c.id&&a.identity>=identity_base&&a.identity-identity_base<scenario.players,"valid server-owned assignment");
    c.id=a.identity;c.base=a.position;
    if(!c.owned.generation){
        c.owned=spawn(c.world,c.identity,c.authoritative,c.id,{0,c.base});
        const uint64_t other=identity_base+(c.id-identity_base+1)%scenario.players;
        c.hidden=spawn(c.world,c.identity,c.authoritative,other,{0,-99});
        require(e::ecs_add(c.world,c.owned,c.predicted,&c.base)==e::ECS_OK,"locally predicted component");
    }else{
        const auto *id=static_cast<const n::NetworkIdentity *>(e::ecs_get_const(c.world,c.owned,c.identity));
        const Authority start{0,c.base};
        require(id&&id->id==c.id&&e::ecs_set(c.world,c.owned,c.authoritative,&start)==e::ECS_OK&&
                e::ecs_set(c.world,c.owned,c.predicted,&c.base)==e::ECS_OK,"reconnect restores authority, not discarded prediction");
    }
    prepare_commands(c,scenario,delay);
}
struct Counters {uint64_t snapshot{},accepted_bytes{},rejected_bytes{};uint32_t accepted{},rejected{};};
Owner *find_owner(Owner *owners,uint32_t count,t::NetPeerId peer){
    for(uint32_t i=0;i<count;++i)if(equal(owners[i].peer,peer))return owners+i;
    return nullptr;
}
void server_poll(t::NetServer &server,e::EcsWorld *world,e::EcsComponent value,n::Replicator *replica,Owner *owners,
                 uint32_t count,Counters &c){
    t::NetSessionEvent event{};require(t::net_server_poll(&server,now(),&event).status==n::net_ok,"poll server");
    if(event.kind==t::net_session_connected){
        Owner *owner=nullptr;for(uint32_t i=0;i<count;++i)if(!owners[i].peer.generation){owner=owners+i;break;}
        require(owner,"explicit owner assignment capacity");owner->peer=event.peer;
        auto initial=*static_cast<const Authority *>(e::ecs_get_const(world,owner->entity,value));initial.acknowledged=0;
        require(e::ecs_set(world,owner->entity,value,&initial)==e::ECS_OK,"new authority stream with persistent position");
        const Assignment a{owner->id,initial.position};uint8_t wire[12]{};
        require(s::schema_wire_encode(assignment_schema,&a,wire,sizeof(wire))&&
                 t::net_server_send(&server,event.peer,channel,assign_type,wire,sizeof(wire)).status==n::net_ok,"server-owned assignment");
    }else if(event.kind==t::net_session_message){
        require(event.message.channel==channel&&event.message.type==input_type,"application channel");
        auto *owner=find_owner(owners,count,event.peer);
        require(owner,"selected peer owns its server entity");
        const auto prior=*static_cast<const Authority *>(e::ecs_get_const(world,owner->entity,value));
        Command command{};
        if(!decode_command(event.message.data,event.message.size,&command)||command.seq!=prior.acknowledged+1){
            ++c.rejected;c.rejected_bytes+=event.message.size;
            const auto *same=static_cast<const Authority *>(e::ecs_get_const(world,owner->entity,value));
            require(same->position==prior.position&&same->acknowledged==prior.acknowledged,"invalid local input unchanged");
        }else{
            const Authority next{command.seq,prior.position+(command.delta>0?1:command.delta<0?-1:0)};
            require(s::schema_value_valid(authority_schema,&next)&&e::ecs_set(world,owner->entity,value,&next)==e::ECS_OK,"authoritative step");
            require(t::replica_send_server(replica,&server,event.peer,channel,snapshot_type,++c.snapshot,{visible,&owner->id}).status==n::net_ok,"actual per-peer interest snapshot");
            ++c.accepted;c.accepted_bytes+=event.message.size;
        }
    }else if(event.kind==t::net_session_disconnected){
        auto *owner=find_owner(owners,count,event.peer);require(owner,"disconnect exact owner");owner->peer={};
    }else require(event.kind==t::net_session_none||event.kind==t::net_session_accept_deferred,"server event");
}
void client_poll(Client &c,const Scenario &scenario,uint64_t delay){
    if(c.resume_at>now())return;
    t::NetSessionEvent event{};require(t::net_client_poll(&c.net,now(),&event).status==n::net_ok,"poll client");
    if(event.kind==t::net_session_connected){
        c.authority=event.peer;
        require(!c.previous_authority.generation||!equal(c.previous_authority,c.authority),"fresh authority generation");
    }else if(event.kind==t::net_session_message){
        require(equal(c.authority,event.peer)&&event.message.channel==channel,"selected transport authority");
        if(event.message.type==assign_type){
            Assignment a{};require(s::schema_wire_decode(assignment_schema,event.message.data,event.message.size,&a),"canonical server assignment");
            setup_assignment(c,a,scenario,delay);
            return;
        }
        require(event.message.type==snapshot_type&&c.owned.generation,"snapshot event");
        if(!c.acks){
            auto other=c.previous_authority.generation?c.previous_authority:c.authority;
            if(!c.previous_authority.generation)++other.generation;
            const int32_t before=*position(c);const auto sequence=n::replica_stats(c.replica).last_sequence;
            require(t::replica_receive(c.replica,event,other,channel,snapshot_type)==n::REPLICA_INVALID&&
                    n::replica_stats(c.replica).last_sequence==sequence&&*position(c)==before,"old/wrong transport generation rejected");
        }
        require(t::replica_receive(c.replica,event,c.authority,channel,snapshot_type)==n::REPLICA_OK,"selected loopback peer and shared codec");
        ++c.acks;c.received_bytes+=event.message.size;
        const auto *a=static_cast<const Authority *>(e::ecs_get_const(c.world,c.owned,c.authoritative));
        require(a&&a->acknowledged==c.acks&&a->position==c.base+int32_t(c.acks)*c.direction,"actual authority ack/position");
        require(n::prediction_reconcile(c.history,n::replica_stats(c.replica).last_sequence,a->acknowledged,&a->position,sizeof(a->position),
                    buffers(c),client_step)==n::PREDICTION_OK,"authoritative correction/pending replay");
        require(*position(c)==c.base+int32_t(c.acks+2*(scenario.commands-c.acks))*c.direction&&n::prediction_stats(c.history).pending==scenario.commands-c.acks,"exact correction and replay");
        const auto *hidden=static_cast<const Authority *>(e::ecs_get_const(c.world,c.hidden,c.authoritative));
        require(hidden&&hidden->position==-99&&!hidden->acknowledged,"interest filter never sends other state");
        const auto elapsed=now()-c.began;if(elapsed>c.max_latency)c.max_latency=elapsed;
    }else require(event.kind==t::net_session_none,"client event");
    if(c.id)flush_commands(c,scenario);
}
bool all_done(const Client *clients,const Scenario &s){
    for(uint32_t i=0;i<s.players;++i)if(clients[i].acks!=s.commands||clients[i].negative_sent!=2)return false;
    return true;
}
void report(const Client *clients,const Scenario &s,const Counters &c){
    uint64_t max_latency{},bytes{};uint32_t pressure{};
    for(uint32_t i=0;i<s.players;++i){
        max_latency=clients[i].max_latency>max_latency?clients[i].max_latency:max_latency;
        bytes+=clients[i].received_bytes;pressure+=clients[i].backpressure;
        require(clients[i].acks==s.commands&&clients[i].sent_count==s.commands&&
                n::prediction_stats(clients[i].history).pending==0&&
                *static_cast<const int32_t *>(e::ecs_get_const(clients[i].world,clients[i].owned,clients[i].predicted))==clients[i].base+int32_t(s.commands)*clients[i].direction,"final convergence");
        if(s.tx_bytes<sizeof(clients[i].first)*s.commands)require(clients[i].backpressure>0,"actual bounded transport backpressure");
    }
    printf("Authority %u peers: accepted %u rejected %u, client backpressure %u, snapshot payload %llu B, max local prediction-to-ack %llums, source input payload %llu B\n",
           s.players,c.accepted,c.rejected,pressure,static_cast<unsigned long long>(bytes),static_cast<unsigned long long>(max_latency),static_cast<unsigned long long>(c.accepted_bytes));
}
void run(const Scenario &scenario){
    require(scenario.players>=2&&scenario.players<=player_budget&&scenario.commands&&scenario.commands<=command_budget,"explicit fixture budget");
    auto *world=e::ecs_create({scenario.players+2,8,8});e::EcsComponent identity{},value{};
    require(world&&n::net_register_identity(world,&identity)==e::ECS_OK&&e::ecs_register(world,authority_schema.storage,&value)==e::ECS_OK,"authority ECS");
    auto *owners=static_cast<Owner *>(calloc(scenario.players,sizeof(Owner)));
    auto *clients=static_cast<Client *>(calloc(scenario.players,sizeof(Client)));
    require(owners&&clients,"explicit per-peer fixture storage");
    for(uint32_t i=0;i<scenario.players;++i){
        owners[i].id=identity_base+i;owners[i].entity=spawn(world,identity,value,owners[i].id,{});
    }
    const s::ComponentBinding binding{&authority_schema,value};
    auto *replica=n::replica_create(world,identity,&binding,1,{scenario.players,scenario.players,256,4096});require(replica,"server replica");
    t::NetServer server{};n::NetAddress bound{};
    const t::NetSessionConfig server_config{{256,512},1,2000,1000};
    const t::NetSessionConfig client_config{{256,scenario.tx_bytes},1,2000,1000};
    require(n::net_address(&bound,"127.0.0.1",0).status==n::net_ok&&
            t::net_server_open(&server,&bound,int(scenario.players),scenario.players,server_config).status==n::net_ok&&
            n::net_local_address(server.listener,&bound).status==n::net_ok,"actual bounded loopback server");
    for(uint32_t i=0;i<scenario.players;++i){
        auto &c=clients[i];c=Client{};c.direction=i%2?-1:1;c.world=e::ecs_create({8,8,8});e::EcsComponent dummy{};
        require(c.world&&e::ecs_register(c.world,{0,1,e::ECS_ARCHETYPE},&dummy)==e::ECS_OK&&
                n::net_register_identity(c.world,&c.identity)==e::ECS_OK&&e::ecs_register(c.world,authority_table.storage,&c.authoritative)==e::ECS_OK&&
                e::ecs_register(c.world,{sizeof(int32_t),alignof(int32_t),e::ECS_SPARSE},&c.predicted)==e::ECS_OK,"client ECS schema IDs");
        create_replica(c,scenario);
        require(t::net_client_open(&c.net,&bound,client_config,now()).status==n::net_ok,"independent actual client");
    }
    Counters counters{};
    auto drive=[&](uint32_t accepted,uint32_t rejected){
        const auto deadline=now()+10000;
        while(now()<deadline&&(counters.accepted<accepted||counters.rejected<rejected||!all_done(clients,scenario))){
            server_poll(server,world,value,replica,owners,scenario.players,counters);
            for(uint32_t i=0;i<scenario.players;++i)client_poll(clients[i],scenario,i%2?scenario.delayed_poll_ms:0);
            usleep(1000);
        }
        require(counters.accepted==accepted&&counters.rejected==rejected&&all_done(clients,scenario),"all peer commands acknowledged and local bad inputs refused");
    };
    drive(scenario.players*scenario.commands,scenario.players*2);
    report(clients,scenario,counters);
    if(scenario.reconnect){
        auto &c=clients[0];const uint64_t id=c.id;Owner *owner=nullptr;
        for(uint32_t i=0;i<scenario.players;++i)if(owners[i].id==id){owner=owners+i;break;}
        require(owner&&owner->peer.generation,"reconnect owner");
        const auto previous=*static_cast<const Authority *>(e::ecs_get_const(world,owner->entity,value));
        const Command pending{uint64_t(scenario.commands)+1,2*c.direction};uint8_t wire[12]{};
        require(s::schema_wire_encode(command_schema,&pending,wire,sizeof(wire))&&
                n::prediction_push(c.history,pending.seq,wire,sizeof(wire),buffers(c),client_step)==n::PREDICTION_OK&&
                n::prediction_stats(c.history).pending==1&&*position(c)==previous.position+2*c.direction,"unsent pending prediction before reconnect");
        c.previous_authority=c.authority;
        require(t::net_client_disconnect(&c.net,now()).status==n::net_ok,"orderly actual disconnect");
        bool closed=false;const auto deadline=now()+3000;
        while(now()<deadline&&(!closed||owner->peer.generation)){
            server_poll(server,world,value,replica,owners,scenario.players,counters);
            if(!closed){t::NetSessionEvent event{};require(t::net_client_poll(&c.net,now(),&event).status==n::net_ok,"closing client poll");
                if(event.kind==t::net_session_disconnected)closed=true;else require(event.kind==t::net_session_none,"closing event");}
            usleep(1000);
        }
        require(closed&&!owner->peer.generation,"actual both-side disconnect");
        t::net_client_close(&c.net);
        require(n::prediction_reset(c.history)&&n::prediction_stats(c.history).pending==0,"discard old-stream pending");
        n::replica_destroy(c.replica);create_replica(c,scenario);
        c.authority={};c.id=0;c.acks=c.sent_count=c.negative_sent=c.backpressure=0;c.began=c.resume_at=c.max_latency=c.received_bytes=0;
        require(t::net_client_open(&c.net,&bound,client_config,now()).status==n::net_ok,"actual reconnect");
        drive((scenario.players+1)*scenario.commands,(scenario.players+1)*2);
        require(c.id==id&&c.base==previous.position&&*position(c)==previous.position+int32_t(scenario.commands)*c.direction,"fresh generation converges from persistent authority, not old unsent input");
        printf("Reconnect: discarded unsent prediction, fresh generation, persistent authoritative base %d, final %d, backpressure %u\n",previous.position,*position(c),c.backpressure);
    }
    const uint32_t streams=scenario.players+(scenario.reconnect?1u:0u);
    require(counters.accepted_bytes==uint64_t(streams)*scenario.commands*12&&counters.rejected_bytes==uint64_t(streams)*23,"actual application payload totals");
    for(uint32_t i=0;i<scenario.players;++i){auto &c=clients[i];t::net_client_close(&c.net);n::replica_destroy(c.replica);n::prediction_destroy(c.history);e::ecs_destroy(c.world);}
    free(clients);free(owners);t::net_server_close(&server);n::replica_destroy(replica);e::ecs_destroy(world);
}
}
int main(int argc,char **argv){
    require(s::schema_valid(command_schema)&&s::schema_valid(authority_schema)&&s::schema_valid(authority_table)&&s::schema_valid(assignment_schema),"fixture schemas");
    if(argc==1)run({2,3,512,0,false});
    else if(argc==2&&!strcmp(argv[1],"--scale"))run({32,12,40,20,true});
    else return 2;
    puts("Actual selected loopback peers: server authority, interest, native ECS codec, local prediction/correction/replay PASS");
}
