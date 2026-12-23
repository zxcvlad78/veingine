#pragma once
#include "veingine/ecs/types.hpp"

namespace veingine::ecs {
enum class EcsAccessMode : uint8_t { Read, Write };
struct EcsAccess {
    EcsComponent component;
    EcsAccessMode mode;
};
// Development-only declaration check for trusted callbacks, not a sandbox.
// The scheduler owns this scope and the structural barrier. The access list
// must be sorted, unique and alive for the scope. Write includes Read.
// Ordinary ECS APIs are checked on this thread, not previously borrowed raw
// pointers, external memory or unmanaged threads.
struct EcsAccessScope {
    EcsWorld *world{};
    const EcsAccess *access{};
    uint32_t count{};
    bool violated{};
};
#ifdef VEINGINE_ECS_CHECK_ACCESS
inline constexpr bool ecs_access_checks_enabled=true;
bool ecs_access_begin(EcsAccessScope *,EcsWorld *,const EcsAccess *,uint32_t count);
// Returns false if any access was rejected, including ignored API failures.
bool ecs_access_end(EcsAccessScope *);
#else
inline constexpr bool ecs_access_checks_enabled=false;
inline bool ecs_access_begin(EcsAccessScope *,EcsWorld *,const EcsAccess *,uint32_t){return true;}
inline bool ecs_access_end(EcsAccessScope *){return true;}
#endif
} // namespace veingine::ecs
