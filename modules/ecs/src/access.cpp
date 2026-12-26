#include "detail.hpp"

namespace veingine::ecs {

#ifdef VEINGINE_ECS_CHECK_ACCESS
constinit thread_local EcsAccessScope *access_scope;
bool ecs_access_begin(EcsAccessScope *scope,EcsWorld *w,const EcsAccess *access,uint32_t count){
    if(access_scope)return violation();
    if(!scope||!w||!w->structure_locked||w->read_locked||(count&&!access))return false;
    for(uint32_t i=0;i<count;++i)
        if(access[i].component>=w->component_count||access[i].mode>EcsAccessMode::Write||
           (i&&access[i-1].component>=access[i].component))return false;
    *scope={w,access,count,false};access_scope=scope;return true;
}
bool ecs_access_end(EcsAccessScope *scope){
    if(!access_scope)return false;
    if(access_scope!=scope)return violation();
    const bool ok=!scope->violated;access_scope=nullptr;*scope={};return ok;
}
#endif

} // namespace veingine::ecs
