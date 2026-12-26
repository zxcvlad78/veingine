#include "query_internal.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"

namespace veingine::ecsdb::detail {
constinit thread_local bool query_scope_active;
vng_status status_from_ecs(ecs::EcsStatus status){
    switch(status){
    case ecs::ECS_OK:return VNG_OK;
    case ecs::ECS_LIMIT:return VNG_LIMIT;
    case ecs::ECS_MEMORY:return VNG_MEMORY;
    case ecs::ECS_NOT_FOUND:return VNG_NOT_FOUND;
    case ecs::ECS_STALE:return VNG_STALE;
    default:return VNG_INVALID;
    }
}

namespace {
bool map_filter(const Database *db,const uint32_t *indices,uint32_t count,ecs::EcsComponent *out){
    if(count&&!indices)return false;
    for(uint32_t i=0;i<count;++i){
        const auto *entry=schema::registry_entry(db,indices[i]);
        if(!entry)return false;
        out[i]=entry->binding.component;
    }
    algorithm::heap_sort(out,count,[](auto a,auto b){return a<b;});
    for(uint32_t i=1;i<count;++i)if(out[i-1]==out[i])return false;
    return true;
}
bool contains(ecs::EcsTypes filter,ecs::EcsComponent component){
    for(uint32_t i=0;i<filter.count;++i)if(filter.ids[i]==component)return true;
    return false;
}
bool valid_span(const void *p,size_t bytes){
    return p&&uintptr_t(p)<=UINTPTR_MAX-bytes;
}
bool overlap(const void *a,size_t na,const void *b,size_t nb){
    return na&&nb&&uintptr_t(a)<uintptr_t(b)+nb&&uintptr_t(b)<uintptr_t(a)+na;
}
QueryResult deliver(const vng_query_v2 &request,size_t row_bytes,uint32_t count,
    vng_query_visit_v2 visitor,void *user){
    const auto result=visitor(user,request.entities,request.wire,count,row_bytes);
    if(result==VNG_QUERY_STOP)return {VNG_QUERY_STOP,nullptr};
    return result==VNG_OK?QueryResult{VNG_OK,nullptr}:QueryResult{VNG_BACKEND_ERROR,"native query visitor failed"};
}
QueryResult query_batches(uint64_t session,ecs::EcsQuery &query,const vng_query_v2 &request,
    const schema::RegistryEntry *projection,vng_query_visit_v2 visitor,void *user,const QueryControl *control){
    const size_t row_bytes=projection?projection->wire_size:0;
    auto *wire=static_cast<uint8_t *>(request.wire);
    ecs::EcsBatch batch{};
    ecs::EcsStatus next{};
    uint32_t filled=0,processed=0;
    // Small native sparse/archetype batches share the same caller scratch.
    // Deliver complete chunks (plus a final remainder), not one FFI call
    // per native batch. The structure barrier preserves every borrowed row.
    while((next=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t stride=0;
        const uint8_t *column=nullptr;
        if(projection&&projection->binding.schema->storage.size){
            column=static_cast<const uint8_t *>(ecs::ecs_batch_column_const(&batch,projection->binding.component,&stride));
            if(!column||stride<projection->binding.schema->storage.size||stride>SIZE_MAX/batch.count)
                return QueryResult{VNG_INVALID,"native query projection column unavailable"};
        }
        for(uint32_t row=0;row<batch.count;){
            const auto remaining=batch.count-row,available=request.capacity-filled;
            const auto count=remaining<available?remaining:available;
            if(control){
                if(count>control->max_rows-processed)return {VNG_LIMIT,"query row limit exceeded"};
                if(control->prepare_rows&&!control->prepare_rows(control->user,count,row_bytes,
                    projection?projection->binding.schema->property_count:0))return {VNG_LIMIT,"query native work budget exceeded"};
                processed+=count;
            }
            for(uint32_t i=0;i<count;++i){
                const auto e=batch.entities[row+i];
                request.entities[filled+i]={session,e.index,e.generation};
                if(projection&&!schema::registry_wire_encode(*projection,column?column+size_t(row+i)*stride:nullptr,
                    row_bytes?wire+size_t(filled+i)*row_bytes:nullptr,row_bytes))
                    return QueryResult{VNG_INVALID,"native query component encode failed"};
            }
            row+=count;filled+=count;
            if(filled==request.capacity){
                const auto result=deliver(request,row_bytes,filled,visitor,user);
                if(result.status!=VNG_OK)return result;
                filled=0;
            }
        }
    }
    if(next!=ecs::ECS_END)return QueryResult{status_from_ecs(next),"native query invalidated"};
    return filled?deliver(request,row_bytes,filled,visitor,user):QueryResult{VNG_OK,nullptr};
}
} // namespace
QueryResult query_execute(const Database *db,uint64_t session,ecs::EcsComponent *workspace,
    const vng_query_v2 &request,vng_query_visit_v2 visitor,void *user,const QueryControl *control){
    if(!db||!visitor||!schema::registry_world(db)||((request.required_count||request.excluded_count)&&!workspace))
        return {VNG_INVALID,"invalid query context"};
    if(query_scope_active)return {VNG_BAD_STATE,"native query is read-only"};
    const auto types=schema::registry_count(db);
    if(request.required_count>types||request.excluded_count>types-request.required_count||
       !request.capacity||size_t(request.capacity)>SIZE_MAX/sizeof(vng_entity))
        return QueryResult{VNG_INVALID,"invalid native query counts"};
    const size_t entity_bytes=size_t(request.capacity)*sizeof(vng_entity);
    if(!valid_span(request.entities,entity_bytes)||uintptr_t(request.entities)%alignof(vng_entity))
        return QueryResult{VNG_INVALID,"invalid native query entity buffer"};
    auto *required=workspace;
    auto *excluded=required?required+request.required_count:nullptr;
    if(!map_filter(db,request.required,request.required_count,required)||
       !map_filter(db,request.excluded,request.excluded_count,excluded))
        return QueryResult{VNG_INVALID,"unknown or duplicate native query filter"};
    const ecs::EcsTypes include{required,request.required_count},exclude{excluded,request.excluded_count};
    const schema::RegistryEntry *projection=nullptr;
    if(request.projection!=VNG_ECSDB_NO_PROJECTION){
        projection=schema::registry_entry(db,request.projection);
        if(!projection||!contains(include,projection->binding.component))
            return QueryResult{VNG_INVALID,"native query projection must be required"};
    }
    const size_t bytes=projection?projection->wire_size:0;
    if(bytes&&size_t(request.capacity)>SIZE_MAX/bytes)
        return QueryResult{VNG_LIMIT,"native query wire size overflow"};
    const size_t wire_bytes=bytes*size_t(request.capacity);
    if((wire_bytes&&(!valid_span(request.wire,wire_bytes)||request.wire_capacity<wire_bytes||
                     overlap(request.entities,entity_bytes,request.wire,wire_bytes)))||
       (!wire_bytes&&(request.wire||request.wire_capacity)))
        return QueryResult{VNG_INVALID,"invalid native query wire buffer"};
    auto *world=schema::registry_world(db);
    // Existing scheduler barrier owns structural exclusivity. An exclusive
    // session may take it, but never borrow or release another owner's lock.
    if(!ecs::ecs_lock_read(world))return QueryResult{VNG_BAD_STATE,"native query requires exclusive structural read phase"};
    query_scope_active=true;
    ecs::EcsQuery query{};
    QueryResult result{VNG_BACKEND_ERROR,"native query failed"};
    try{
        const auto begun=ecs::ecs_query_begin(world,include,exclude,&query);
        result=begun==ecs::ECS_OK?query_batches(session,query,request,projection,visitor,user,control):
            QueryResult{status_from_ecs(begun),"invalid native query composition"};
    }catch(...){result=QueryResult{VNG_BACKEND_ERROR,"native query callback threw an exception"};}
    query_scope_active=false;
    ecs::ecs_unlock_read(world);
    return result;
}
} // namespace veingine::ecsdb::detail
