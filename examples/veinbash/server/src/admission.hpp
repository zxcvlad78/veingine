#pragma once
#include "simulation/match/match.hpp"
namespace veingine::examples::veinbash::server {
inline constexpr size_t admission_token_bytes=32;
inline constexpr size_t admission_hex_bytes=admission_token_bytes*2;
struct AdmissionRequest {char principal[128];char ticket[admission_hex_bytes+1];};
struct AdmissionClientFiles {const char *principal{},*ticket_file{};};
struct AdmissionTable;
bool admission_request_valid(const void *);
bool admission_client_read(AdmissionClientFiles,AdmissionRequest *);
void admission_request_clear(AdmissionRequest *);
AdmissionTable *admission_read(const MatchRuntime &,const char *private_roster_file);
void admission_destroy(AdmissionTable *);
uint32_t admission_count(const AdmissionTable *);
uint32_t admission_player(const AdmissionTable *,uint32_t seat);
// Result is the configured seat ordinal, never a caller-provided entity.
// UINT32_MAX rejects unknown principal or invalid ticket, without disclosure.
uint32_t admission_verify(const AdmissionTable *,const AdmissionRequest &);
}
