#pragma once
#include "simulation/economy/logistics.hpp"

namespace veingine::examples::veinbash {
struct Recruitment;
enum RecruitmentStatus {
    RECRUITMENT_OK, RECRUITMENT_INVALID, RECRUITMENT_OWNER, RECRUITMENT_BLOCKED,
    RECRUITMENT_INSUFFICIENT, RECRUITMENT_LIMIT, RECRUITMENT_BUSY, RECRUITMENT_CAPACITY
};
enum RecruitmentPhase : uint8_t { RECRUITMENT_TRAINING, RECRUITMENT_WAITING, RECRUITMENT_COMPLETE };
struct RecruitmentTask {
    ecs::EcsEntity owner;
    uint32_t recruitment;
    uint64_t elapsed_ns;
    RecruitmentPhase phase;
    RecruitmentStatus status;
    ecs::EcsEntity spawned;
};
// One sparse training task per building; all borrowed dependencies outlive
// this runtime. Setup on world owner thread; failed setup discards world.
Recruitment *recruitment_create(World *,Actors *,Logistics *,const EconomyDefinitions *);
void recruitment_destroy(Recruitment *);
// Start after sealed bootstrap, at a live owned completed facility. A
// waiting task of the same option resumes elapsed work; selecting another
// valid option replaces waiting progress. Running work cannot be overridden.
// Materials remain actual stock until completion, so cancellation costs none.
RecruitmentStatus recruitment_start(Recruitment *,ecs::EcsEntity owner,ecs::EcsEntity building,
                                    uint32_t recruitment);
RecruitmentStatus recruitment_cancel(Recruitment *,ecs::EcsEntity owner,ecs::EcsEntity building);
bool recruitment_task(const Recruitment *,ecs::EcsEntity building,RecruitmentTask *);
// Advance fixed work after movement/logistics/construction. A spawn requires
// actual free access ground and all input stock; failure leaves stock intact,
// with explicit waiting status (retry via start; no costly polling of a full
// actor set every tick at blocked access). New actors own empty inventories.
bool recruitment_tick(Recruitment *,uint64_t dt_ns);
} // namespace veingine::examples::veinbash
