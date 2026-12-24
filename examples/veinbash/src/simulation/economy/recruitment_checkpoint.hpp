#pragma once
#include "simulation/world/checkpoint_support.hpp"
#include "simulation/economy/recruitment.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
// Native training clock and last committed newborn stable reference (zero if
// disposed since completion). Never spawn or consume inputs on deserialization.
struct RecruitmentCheckpointRow {
    uint64_t building{},owner{},spawned{},elapsed_ns{};
    uint32_t sequence{},phase{},status{};
    char recruitment[128]{};
};
extern const schema::Schema recruitment_checkpoint_schema;
bool recruitment_checkpoint_collect(const Recruitment *,RecruitmentCheckpointRow *,uint32_t capacity,uint32_t *count);
// Only unpublished candidate with restored inventory/world identity and
// empty recruitment pool. Exact sparse execution sequence is preserved.
bool recruitment_checkpoint_restore(Recruitment *,const RecruitmentCheckpointRow *,uint32_t count,size_t scratch_bytes);
bool recruitment_checkpoint_claim(const Recruitment *,CheckpointComponents);
}
