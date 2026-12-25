#include "detail.hpp"
#include <stdio.h>
#include <string.h>

namespace veingine::ecsdb {
namespace {
bool key_char(char c){
    return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.';
}
bool copy_key(char *out,const char *key){
    if(!key)return false;
    size_t i=0;
    for(;i+1<draft_diagnostic_key_capacity&&key[i];++i)out[i]=key_char(key[i])?key[i]:'?';
    out[i]=0;return key[i]!=0;
}
const char *status_text(ecs::EcsStatus s){
    switch(s){
    case ecs::ECS_OK:return "ok";
    case ecs::ECS_INVALID:return "invalid";
    case ecs::ECS_LIMIT:return "capacity limit";
    case ecs::ECS_MEMORY:return "allocation failed";
    case ecs::ECS_EXISTS:return "already exists";
    case ecs::ECS_NOT_FOUND:return "not found";
    case ecs::ECS_END:return "end";
    case ecs::ECS_STALE:return "stale";
    }
    return "unknown status";
}
}
void diagnose(DraftDiagnostic *out,DraftError code,const char *component,const char *field,ecs::EcsStatus status){
    if(!out)return;
    *out={};out->code=code;out->ecs_status=status;
    const bool c=copy_key(out->component,component),f=copy_key(out->field,field);
    out->truncated=c||f;
}
const schema::Property *find_property(const schema::Schema &s,const char *key){
    if(!key)return nullptr;
    for(uint32_t i=0;i<s.property_count;++i)if(!strcmp(key,s.properties[i].key))return s.properties+i;
    return nullptr;
}
const char *draft_error_text(DraftError code){
    switch(code){
    case DraftError::none:return "ok";
    case DraftError::invalid_argument:return "invalid draft argument";
    case DraftError::expected_table:return "expected a Lua table";
    case DraftError::stack_limit:return "Lua stack capacity exceeded";
    case DraftError::invalid_component_key:return "invalid component key";
    case DraftError::unknown_component:return "unknown component";
    case DraftError::duplicate_component:return "duplicate component";
    case DraftError::component_not_present:return "component not present in draft";
    case DraftError::invalid_field_key:return "invalid field key";
    case DraftError::unknown_field:return "unknown field";
    case DraftError::wrong_value_type:return "wrong Lua value type";
    case DraftError::invalid_value:return "invalid or out-of-range field value";
    case DraftError::invalid_component_value:return "component invariant failed";
    case DraftError::invalid_required_default:return "required component default is invalid";
    case DraftError::invalid_composition:return "invalid ECS composition";
    case DraftError::ecs_failure:return "ECS operation failed";
    }
    return "unknown draft error";
}
bool draft_diagnostic_format(const DraftDiagnostic &d,char *out,size_t capacity){
    if(!out||!capacity)return false;
    // Explicit max width even if a caller constructed a diagnostic manually.
    const bool include_status=d.code==DraftError::ecs_failure||
        (d.code==DraftError::invalid_composition&&d.ecs_status!=ecs::ECS_INVALID);
    const int n=snprintf(out,capacity,"%s%s%.*s%s%.*s%s%s%s",
        draft_error_text(d.code),d.component[0]?" component=":"",
        int(sizeof(d.component)),d.component,d.field[0]?" field=":"",
        int(sizeof(d.field)),d.field,d.truncated?" (key truncated)":"",
        include_status?": ":"",include_status?status_text(d.ecs_status):"");
    return n>=0&&size_t(n)<capacity;
}
} // namespace veingine::ecsdb
