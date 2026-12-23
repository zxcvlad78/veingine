#include "simulation/match/portable_order.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/content.hpp"
#include <stddef.h>
namespace veingine::examples::veinbash {
namespace {
using schema::Property;using schema::PropertyType;
constexpr Property fields[]{
    {"key","Command",PropertyType::text,offsetof(PortableOrderRequest,key),sizeof(PortableOrderRequest::key)},
    {"actor","Actor",PropertyType::u64,offsetof(PortableOrderRequest,actor),0},
    {"source","Source",PropertyType::u64,offsetof(PortableOrderRequest,source),0},
    {"target","Target",PropertyType::u64,offsetof(PortableOrderRequest,target),0},
    {"quantity","Quantity",PropertyType::u64,offsetof(PortableOrderRequest,quantity),0},
    {"resource","Resource",PropertyType::text,offsetof(PortableOrderRequest,resource),sizeof(PortableOrderRequest::resource)},
    {"x","X",PropertyType::f32,offsetof(PortableOrderRequest,x),0},
    {"z","Z",PropertyType::f32,offsetof(PortableOrderRequest,z),0},
    {"append","Append",PropertyType::boolean,offsetof(PortableOrderRequest,append),0}};
bool valid(const void *p){const auto &r=*static_cast<const PortableOrderRequest *>(p);return r.actor&&r.key[0]&&bool(r.resource[0])==bool(r.quantity);}
PortableOrderResult fail(PortableOrderStatus status){return {status,{ORDER_INVALID,0,1,0}};}
}
const schema::Schema portable_order_schema{"veinbash.command.order","Actor order",fields,nullptr,
    {sizeof(PortableOrderRequest),alignof(PortableOrderRequest),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid,1};
PortableOrderResult match_issue_portable(MatchRuntime *m,ecs::EcsEntity trusted_owner,const PortableOrderRequest &r){
    if(!m||m->failed)return fail(PORTABLE_INVALID);
    if(!world_identity_enabled(m->world))return fail(PORTABLE_DISABLED);
    if(!schema::schema_value_valid(portable_order_schema,&r))return fail(PORTABLE_INVALID);
    OrderKind kind{};if(!order_kind(r.key,&kind))return fail(PORTABLE_INVALID);
    const auto actor=world_resolve_identity(m->world,r.actor);
    const auto source=r.source?world_resolve_identity(m->world,r.source):ecs::EcsEntity{};
    const auto target=r.target?world_resolve_identity(m->world,r.target):ecs::EcsEntity{};
    if(!actor.generation||(r.source&&!source.generation)||(r.target&&!target.generation))return fail(PORTABLE_UNKNOWN_ID);
    uint32_t resource{};if(r.resource[0]&&!content_find_resource(*m->world.content,r.resource,&resource))return fail(PORTABLE_INVALID);
    // Same authority as the local enum adapter. Key is resolved exactly once;
    // owner, visibility, queue rules and the real subsystem remain in Match.
    return {PORTABLE_SUBMITTED,match_issue(m,trusted_owner,&actor,1,{kind,source,target,{resource,r.quantity},r.x,r.z},r.append)};
}
PortableOrderResult match_issue_portable_wire(MatchRuntime *m,ecs::EcsEntity trusted_owner,uint64_t signature,const void *wire,size_t size){
    if(signature!=schema::schema_wire_signature(portable_order_schema))return fail(PORTABLE_INVALID);
    PortableOrderRequest request{};
    if(!schema::schema_wire_decode(portable_order_schema,wire,size,&request))return fail(PORTABLE_INVALID);
    return match_issue_portable(m,trusted_owner,request);
}
} // namespace veingine::examples::veinbash
