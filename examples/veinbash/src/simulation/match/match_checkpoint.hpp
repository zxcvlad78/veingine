#pragma once
#include "simulation/match/match.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
// One authoritative match clock, consistent with the logistics tick cursor.
// Entity identity rows and issued watermark belong to world_identity; no
// duplication here. The exact immutable content/session fingerprint is a
// required enclosing-format check, not inferred from equal tick length.
struct MatchCheckpointHeader {uint64_t tick{},step_ns{};uint32_t player_count{};};
struct MatchCheckpointPlayer {uint64_t entity{};char id[128]{},start[128]{};};
extern const schema::Schema match_checkpoint_header_schema,match_checkpoint_player_schema;
// Creates a private paused restore candidate using the same actual runtime
// setup. Authored map placements, free-standing deposits and player shells
// exist; no HQ placement, initial actors, stock grants, seal or fog. Native
// systems can be restored by the owner-thread save loader, not normal commands.
MatchRuntime *match_create_checkpoint_candidate(const Content *,const EconomyContent *,const EnvironmentConfig *,
                                                const MatchConfig &,MatchObservation={},char *error=nullptr,size_t error_capacity=0);
bool match_checkpoint_collect(const MatchRuntime &,MatchCheckpointHeader *,MatchCheckpointPlayer *,uint32_t capacity);
// Rebuild the optional read-only presentation snapshot of a fully restored,
// unpublished candidate. Previous tick contact/impact events are not replayed.
void match_checkpoint_refresh_observation(MatchRuntime &);
// Only an unpublished candidate after its exact world identity/link and all
// authoritative simulation data (including logistics clock) are restored.
// Validate full authored player roster, rebuild owner lookup and allocate the
// actual Fog using restored player handles. Fog history is restored separately.
// The candidate REMAINS paused: only a complete save loader may later publish.
bool match_checkpoint_restore_metadata(MatchRuntime &,const MatchCheckpointHeader &,const MatchCheckpointPlayer *,uint32_t count,
                                       size_t fog_budget,size_t scratch_bytes);
}
