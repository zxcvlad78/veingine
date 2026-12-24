#pragma once
#include "options.hpp"
#include "simulation/match/match.hpp"
#include "content/content.hpp"
#include "content/session_schema.hpp"
#include "veingine/assets/server.hpp"
#include <signal.h>
namespace veingine::examples::veinbash::server {
// Stable owner object; ContentLimits is borrowed by immutable asset loaders.
// MatchRuntime borrows all content until destroy, so close in reverse order.
struct MatchSession {
    ContentLimits limits{4096,16u<<20,16u<<20,1u<<20,8000000};
    assets::AssetServer *assets{};
    SessionSchemas schemas;assets::AssetHandle content_handle{};
    MatchRuntime *match{};
    uint64_t selection_fingerprint{}; // non-cryptographic, not content negotiation
    uint64_t authority_fingerprint{}; // exact four root role + selected schema bytes, not auth
    uint32_t resolved_mods{};
};
bool session_open(MatchSession *,const Options &,const volatile sig_atomic_t *stop);
// Explicit local operator paths, never remote commands. No disk I/O in ticks.
bool session_save_output_available(const Options &);
MatchSaveStatus session_save(const MatchSession &,const Options &);
void session_close(MatchSession *);
} // namespace veingine::examples::veinbash::server
