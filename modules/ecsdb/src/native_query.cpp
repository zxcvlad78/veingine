#include "native_internal.hpp"
#include "query_internal.hpp"
#include <stdlib.h>
#include <string.h>

namespace veingine::ecsdb::detail {
extern "C" vng_status native_query(void *ctx,const vng_query_v2 *spec,vng_query_visit_v2 visitor,void *user){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    const auto allowed=permit(*s,VNG_ECSDB_READ|VNG_ECSDB_QUERY);if(allowed!=VNG_OK)return allowed;
    if(!spec||!visitor)return error(*s,VNG_INVALID,"invalid native query arguments");
    const auto request=*spec;
    const auto result=query_execute(s->db,s->id,s->query_types,request,visitor,user);
    if(result.message)return error(*s,result.status,result.message);
    success(*s);return result.status;
}
namespace {
template<class T>bool reserve(T **ptr,size_t *capacity,size_t need){
    if(need<=*capacity)return true;
    if(need>SIZE_MAX/sizeof(T))return false;
    auto *next=static_cast<T *>(realloc(*ptr,need*sizeof(T)));
    if(!next)return false;
    *ptr=next;*capacity=need;return true;
}
}
extern "C" vng_status native_query_projected(void *ctx,const vng_query_v3 *spec,vng_query_visit_v2 visitor,void *user){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    const auto allowed=permit(*s,VNG_ECSDB_READ|VNG_ECSDB_QUERY|VNG_ECSDB_PROJECT);
    if(allowed!=VNG_OK)return allowed;
    if(!spec||!visitor)return error(*s,VNG_INVALID,"invalid projected query arguments");
    const auto request=*spec;const auto types=schema::registry_count(s->db);
    if(request.required_count>types||request.excluded_count>types-request.required_count||
       request.projection_count>request.required_count||
       (request.projection_count&&!request.projections))
        return error(*s,VNG_INVALID,"invalid projected query counts");
    size_t fields=0;uint32_t previous=0;
    for(uint32_t i=0;i<request.projection_count;++i){
        const auto &p=request.projections[i];
        const auto *entry=schema::registry_entry(s->db,p.component);
        if(!entry||(i&&p.component<=previous)||
           p.field_count>entry->binding.schema->property_count||
           (bool(p.fields)!=bool(p.field_count)))
            return error(*s,VNG_INVALID,"invalid projected query column");
        previous=p.component;
        if(p.field_count>SIZE_MAX-fields)return error(*s,VNG_LIMIT,"query field count overflow");
        if(p.field_count){
            size_t bytes{};
            if(!schema::registry_wire_selected_size(*entry,p.fields,p.field_count,&bytes))
                return error(*s,VNG_INVALID,"invalid projected query fields");
        }
        fields+=p.field_count;
    }
    // Grow only for the actual caller request; V1/V2 and ungranted sessions
    // allocate none of this storage. Every borrowed input is copied before
    // entering the lock, so a callback cannot alter the prepared layout.
    if(!reserve(&s->query_columns,&s->query_column_capacity,request.projection_count)||
       !reserve(&s->query_fields,&s->query_field_capacity,fields))
        return error(*s,VNG_MEMORY,"query projection workspace allocation failed");
    size_t offset=0;
    for(uint32_t i=0;i<request.projection_count;++i){
        const auto &p=request.projections[i];auto &column=s->query_columns[i];
        column={};column.entry=schema::registry_entry(s->db,p.component);column.field_count=p.field_count;
        if(p.field_count){
            auto *copy=s->query_fields+offset;
            memcpy(copy,p.fields,size_t(p.field_count)*sizeof(uint32_t));
            column.fields=copy;offset+=p.field_count;
        }
    }
    const QueryRequest core{request.required,request.required_count,request.excluded,request.excluded_count,
        request.capacity,request.entities,request.wire,request.wire_capacity};
    const auto result=query_execute_projected(s->db,s->id,s->query_types,core,s->query_columns,
        request.projection_count,visitor,user);
    if(result.message)return error(*s,result.status,result.message);
    success(*s);return result.status;
}
}
