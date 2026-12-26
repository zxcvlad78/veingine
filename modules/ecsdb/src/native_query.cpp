#include "native_internal.hpp"
#include "query_internal.hpp"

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
}
