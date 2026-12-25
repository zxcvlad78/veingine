#pragma once
#include "veingine/ecsdb/database.hpp"
namespace veingine::ecsdb {
using Entry=schema::RegistryEntry;
inline void wire_put(uint8_t *p,uint64_t v,size_t n){for(size_t i=0;i<n;++i)p[i]=uint8_t(v>>(8*i));}
inline uint64_t wire_get(const uint8_t *p,size_t n){uint64_t v=0;for(size_t i=0;i<n;++i)v|=uint64_t(p[i])<<(8*i);return v;}
struct Draft { const Database *db; uint8_t *bytes,*present; ecs::EcsComponent *components; const void **initials; uint32_t component_capacity; };
enum class EncodeStatus : uint8_t {ok,invalid,limit};
EncodeStatus entity_encode_status(const Database *,ecs::EcsEntity,void *,size_t,size_t *);
EncodeStatus draft_encode_status(const Draft *,void *,size_t,size_t *);
const Entry *find_entry(const Database *,const char *);
bool draft_add_entry(Draft *,const Entry *);
const schema::Property *find_property(const schema::Schema &,const char *key);
void diagnose(DraftDiagnostic *,DraftError,const char *component=nullptr,const char *field=nullptr,
              ecs::EcsStatus=ecs::ECS_INVALID);
} // namespace veingine::ecsdb
