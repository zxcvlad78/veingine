#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::ecs {

struct EcsWorld;
struct EcsEntity {
    uint32_t index, generation;
};
// Equality includes the generation; an index reused after despawn is a different entity.
constexpr bool operator==(EcsEntity lhs, EcsEntity rhs) {
    return lhs.index == rhs.index && lhs.generation == rhs.generation;
}
using EcsComponent = uint32_t;
// Sorted, unique registered component IDs. No machine-word type limit.
// A query borrows these immutable arrays until it finishes or becomes stale.
struct EcsTypes {
    const EcsComponent *ids;
    uint32_t count;
};
enum EcsStatus { ECS_OK, ECS_INVALID, ECS_LIMIT, ECS_MEMORY, ECS_EXISTS, ECS_NOT_FOUND, ECS_END, ECS_STALE };

} // namespace veingine::ecs
