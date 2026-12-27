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
    uint32_t lo=0,hi=filter.count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;
        if(filter.ids[mid]<component)lo=mid+1;else hi=mid;}
    return lo<filter.count&&filter.ids[lo]==component;
}
bool valid_span(const void *p,size_t bytes){
    return p&&uintptr_t(p)<=UINTPTR_MAX-bytes;
}
bool overlap(const void *a,size_t na,const void *b,size_t nb){
    return na&&nb&&uintptr_t(a)<uintptr_t(b)+nb&&uintptr_t(b)<uintptr_t(a)+na;
}
QueryResult deliver(const QueryRequest &request,size_t row_bytes,uint32_t count,
    vng_query_visit_v2 visitor,void *user){
    const auto result=visitor(user,request.entities,request.wire,count,row_bytes);
    if(result==VNG_QUERY_STOP)return {VNG_QUERY_STOP,nullptr};
    return result==VNG_OK?QueryResult{VNG_OK,nullptr}:QueryResult{VNG_BACKEND_ERROR,"native query visitor failed"};
}
bool bind_columns(ecs::EcsBatch &batch,QueryProjection *projections,uint32_t count){
    for(uint32_t i=0;i<count;++i){
        auto &p=projections[i];p.column=nullptr;p.stride=0;
        const auto size=p.entry->binding.schema->storage.size;
        if(!size)continue;
        p.column=static_cast<const uint8_t *>(ecs::ecs_batch_column_const(&batch,p.entry->binding.component,&p.stride));
        if(!p.column||p.stride<size||p.stride>SIZE_MAX/batch.count)return false;
    }
    return true;
}
bool encode_rows(const QueryProjection &p,uint32_t row,uint32_t count,uint8_t *wire,size_t row_bytes){
    const auto &entry=*p.entry;
    const auto *src=p.column?p.column+size_t(row)*p.stride:nullptr;
    auto *dst=p.bytes?wire+p.offset:nullptr;
    // Select the codec once per contiguous component batch, not per entity.
    if(p.field_count){
        for(uint32_t i=0;i<count;++i)
            if(!schema::registry_wire_selected_encode(entry,p.fields,p.field_count,
                src+size_t(i)*p.stride,dst+size_t(i)*row_bytes,p.bytes))return false;
    }else{
        for(uint32_t i=0;i<count;++i)
            if(!schema::registry_wire_encode(entry,src?src+size_t(i)*p.stride:nullptr,
                dst?dst+size_t(i)*row_bytes:nullptr,p.bytes))return false;
    }
    return true;
}
template<bool single_full>
QueryResult query_batches(uint64_t session,ecs::EcsQuery &query,const QueryRequest &request,
    QueryProjection *projections,uint32_t projection_count,size_t row_bytes,size_t byte_work,uint32_t property_work,
    vng_query_visit_v2 visitor,void *user,const QueryControl *control){
    auto *wire=static_cast<uint8_t *>(request.wire);
    ecs::EcsBatch batch{};
    ecs::EcsStatus next{};
    uint32_t filled=0,processed=0;
    const auto *single=single_full&&projection_count?projections[0].entry:nullptr;
    // Component-major reads match ECS column locality; row-major portable
    // output preserves the caller's compact, unpadded concatenated record.
    while((next=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        const uint8_t *column=nullptr;size_t stride=0;
        if constexpr(single_full){
            // Preserve the measured V2 one-component hot path, particularly
            // sparse queries whose native batches contain only one row.
            if(single&&single->binding.schema->storage.size){
                column=static_cast<const uint8_t *>(ecs::ecs_batch_column_const(&batch,single->binding.component,&stride));
                if(!column||stride<single->binding.schema->storage.size||stride>SIZE_MAX/batch.count)
                    return {VNG_INVALID,"native query projection column unavailable"};
            }
        }else if(!bind_columns(batch,projections,projection_count))
            return {VNG_INVALID,"native query projection column unavailable"};
        for(uint32_t row=0;row<batch.count;){
            const auto remaining=batch.count-row,available=request.capacity-filled;
            const auto count=remaining<available?remaining:available;
            if(control){
                if(count>control->max_rows-processed)return {VNG_LIMIT,"query row limit exceeded"};
                if(control->prepare_rows&&!control->prepare_rows(control->user,count,byte_work,property_work))
                    return {VNG_LIMIT,"query native work budget exceeded"};
                processed+=count;
            }
            for(uint32_t i=0;i<count;++i){
                const auto e=batch.entities[row+i];request.entities[filled+i]={session,e.index,e.generation};
                if constexpr(single_full){
                    if(single&&!schema::registry_wire_encode(*single,column?column+size_t(row+i)*stride:nullptr,
                        row_bytes?wire+size_t(filled+i)*row_bytes:nullptr,row_bytes))
                        return {VNG_INVALID,"native query component encode failed"};
                }
            }
            if constexpr(!single_full)for(uint32_t p=0;p<projection_count;++p)
                if(!encode_rows(projections[p],row,count,row_bytes?wire+size_t(filled)*row_bytes:nullptr,row_bytes))
                    return {VNG_INVALID,"native query component encode failed"};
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
QueryResult query_execute_projected(const Database *db,uint64_t session,ecs::EcsComponent *workspace,
    const QueryRequest &request,QueryProjection *projections,uint32_t projection_count,
    vng_query_visit_v2 visitor,void *user,const QueryControl *control){
    if(!db||!visitor||!schema::registry_world(db)||((request.required_count||request.excluded_count)&&!workspace))
        return {VNG_INVALID,"invalid query context"};
    if(query_scope_active)return {VNG_BAD_STATE,"native query is read-only"};
    const auto types=schema::registry_count(db);
    if(request.required_count>types||request.excluded_count>types-request.required_count||
       projection_count>request.required_count||(projection_count&&!projections)||
       !request.capacity||size_t(request.capacity)>SIZE_MAX/sizeof(vng_entity))
        return {VNG_INVALID,"invalid native query counts"};
    const size_t entity_bytes=size_t(request.capacity)*sizeof(vng_entity);
    if(!valid_span(request.entities,entity_bytes)||uintptr_t(request.entities)%alignof(vng_entity))
        return {VNG_INVALID,"invalid native query entity buffer"};
    auto *required=workspace;
    auto *excluded=required?required+request.required_count:nullptr;
    if(!map_filter(db,request.required,request.required_count,required)||
       !map_filter(db,request.excluded,request.excluded_count,excluded))
        return {VNG_INVALID,"unknown or duplicate native query filter"};
    const ecs::EcsTypes include{required,request.required_count},exclude{excluded,request.excluded_count};
    size_t bytes=0,byte_work=0;uint64_t property_work=0;uint32_t previous=0;
    for(uint32_t i=0;i<projection_count;++i){
        auto &p=projections[i];
        if(!p.entry||!contains(include,p.entry->binding.component))
            return {VNG_INVALID,"native query projection must be required"};
        const auto index=schema::registry_index(db,p.entry);
        if(index>=types||(i&&index<=previous))return {VNG_INVALID,"duplicate or unsorted query projection"};
        previous=index;p.offset=bytes;p.bytes=p.entry->wire_size;
        if(p.field_count){
            if(!schema::registry_wire_selected_size(*p.entry,p.fields,p.field_count,&p.bytes))
                return {VNG_INVALID,"invalid selected query fields"};
        }else if(p.fields)return {VNG_INVALID,"invalid full projection fields"};
        if(p.bytes>SIZE_MAX-bytes)return {VNG_LIMIT,"native query row size overflow"};
        bytes+=p.bytes;
        const auto &s=*p.entry->binding.schema;
        property_work+=p.field_count&&!s.validate?p.field_count:s.property_count;
        // A selected custom-validated component scans its full invariant.
        // Meter that full canonical width as well as selected encode bytes.
        const auto extra=p.field_count&&s.validate?p.entry->wire_size:0;
        if(control&&(p.bytes>SIZE_MAX-byte_work||extra>SIZE_MAX-byte_work-p.bytes))
            return {VNG_LIMIT,"query byte work overflow"};
        if(control)byte_work+=p.bytes+extra;
    }
    if(control&&property_work>UINT32_MAX)return {VNG_LIMIT,"query property work overflow"};
    if(bytes&&size_t(request.capacity)>SIZE_MAX/bytes)
        return {VNG_LIMIT,"native query wire size overflow"};
    const size_t wire_bytes=bytes*size_t(request.capacity);
    if((wire_bytes&&(!valid_span(request.wire,wire_bytes)||request.wire_capacity<wire_bytes||
                     overlap(request.entities,entity_bytes,request.wire,wire_bytes)))||
       (!wire_bytes&&(request.wire||request.wire_capacity)))
        return {VNG_INVALID,"invalid native query wire buffer"};
    auto *world=schema::registry_world(db);
    // Existing scheduler barrier owns structural exclusivity. An exclusive
    // session may take it, but never borrow or release another owner's lock.
    if(!ecs::ecs_lock_read(world))return {VNG_BAD_STATE,"native query requires exclusive structural read phase"};
    query_scope_active=true;
    ecs::EcsQuery query{};
    QueryResult result{VNG_BACKEND_ERROR,"native query failed"};
    try{
        const auto begun=ecs::ecs_query_begin(world,include,exclude,&query);
        if(begun!=ecs::ECS_OK)result={status_from_ecs(begun),"invalid native query composition"};
        else if(!projection_count||(projection_count==1&&!projections[0].field_count))
            result=query_batches<true>(session,query,request,projections,projection_count,bytes,byte_work,
                uint32_t(property_work),visitor,user,control);
        else result=query_batches<false>(session,query,request,projections,projection_count,bytes,byte_work,
            uint32_t(property_work),visitor,user,control);
    }catch(...){result={VNG_BACKEND_ERROR,"native query callback threw an exception"};}
    // No retained borrowed native columns, including aborted/failed visits.
    for(uint32_t i=0;i<projection_count;++i){projections[i].column=nullptr;projections[i].stride=0;}
    query_scope_active=false;
    ecs::ecs_unlock_read(world);
    return result;
}
QueryResult query_execute(const Database *db,uint64_t session,ecs::EcsComponent *workspace,
    const vng_query_v2 &request,vng_query_visit_v2 visitor,void *user,const QueryControl *control){
    QueryProjection projection{};uint32_t count=0;
    if(request.projection!=VNG_ECSDB_NO_PROJECTION){
        projection.entry=schema::registry_entry(db,request.projection);count=1;
    }
    const QueryRequest core{request.required,request.required_count,request.excluded,request.excluded_count,
        request.capacity,request.entities,request.wire,request.wire_capacity};
    return query_execute_projected(db,session,workspace,core,count?&projection:nullptr,count,visitor,user,control);
}
} // namespace veingine::ecsdb::detail
