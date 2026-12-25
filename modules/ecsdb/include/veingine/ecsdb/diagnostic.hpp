#pragma once
#include "veingine/ecs/types.hpp"

namespace veingine::ecsdb {
enum class DraftError : uint8_t {
    none,invalid_argument,expected_table,stack_limit,invalid_component_key,
    unknown_component,duplicate_component,component_not_present,invalid_field_key,
    unknown_field,wrong_value_type,invalid_value,invalid_component_value,
    invalid_required_default,invalid_composition,ecs_failure
};
// Caller-owned snapshot, no borrowed Lua or registry pointers. Key excerpts
// are bounded, ASCII-sanitized (non-key characters become '?') and NUL-ended.
// A truncation flag distinguishes an excerpt from the full stable key.
// No component values are copied into diagnostics.
inline constexpr size_t draft_diagnostic_key_capacity=96;
struct DraftDiagnostic {
    DraftError code{};
    ecs::EcsStatus ecs_status{ecs::ECS_OK};
    bool truncated{};
    char component[draft_diagnostic_key_capacity]{};
    char field[draft_diagnostic_key_capacity]{};
};
const char *draft_error_text(DraftError);
// Formats a diagnostic into caller storage; false means insufficient/invalid
// output storage. On truncation the available output remains NUL-terminated.
bool draft_diagnostic_format(const DraftDiagnostic &,char *out,size_t capacity);
} // namespace veingine::ecsdb
