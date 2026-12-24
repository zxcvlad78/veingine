#pragma once
#include "simulation/match/match.hpp"
namespace veingine::examples::veinbash {
// Explicit technical budgets. The source fingerprint names exact immutable
// authored session inputs (including mods/content/deployment); not a secret.
struct MatchSaveLimits {size_t file_bytes{},scratch_bytes{};uint32_t rows{};};
enum MatchSaveStatus { MATCH_SAVE_OK,MATCH_SAVE_INVALID,MATCH_SAVE_LIMIT,MATCH_SAVE_IO,MATCH_SAVE_UNSUPPORTED };
const char *match_save_status_name(MatchSaveStatus);
MatchSaveStatus match_save_file(const MatchRuntime &,const char *path,uint64_t fingerprint,MatchSaveLimits,bool create_only=false);
// Owner thread, between fixed ticks. Borrowers (including presentation) must
// have been released before calling. On ANY failure *slot remains untouched;
// success swaps in a fully validated live candidate and destroys the old match.
MatchSaveStatus match_load_file(MatchRuntime **slot,const char *path,uint64_t fingerprint,MatchSaveLimits,
                                const Content *,const EconomyContent *,const EnvironmentConfig *,const MatchConfig &,MatchObservation={});
}
