#pragma once
#include "veingine/ecsdb/database.hpp"
namespace veingine::ecsdb {
using Entry=schema::RegistryEntry;
struct Draft { const Database *db; uint8_t *bytes,*present; ecs::EcsComponent *components; const void **initials; uint32_t component_capacity; };
const Entry *find_entry(const Database *,const char *);
bool draft_add_entry(Draft *,const Entry *);
} // namespace veingine::ecsdb
