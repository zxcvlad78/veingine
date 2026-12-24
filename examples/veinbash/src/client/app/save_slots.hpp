#pragma once
#include "client/app/state.hpp"
#include "simulation/match/match_save.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash::client {
inline constexpr size_t save_slot_bytes=64;
struct SaveSlot {char name[save_slot_bytes];};
bool save_slot_valid(const char *);
bool save_directory_open(Client &,const char *override_path,bool diagnostics);
bool save_slot_path(const Client &,const char *slot,char *out,size_t bytes);
// Owns a no-symlink inode pin on success; caller closes after native load.
int save_slot_pin(const Client &,const char *slot,char *pinned_path,size_t bytes);
void save_directory_close(Client &);
bool save_slot_list(const Client &,SaveSlot *,uint32_t capacity,uint32_t *count);
MatchSaveLimits save_limits(const ClientConfig &);
const char *save_status_label(MatchSaveStatus);
extern const schema::Schema save_slot_schema;
bool client_save_named(void *,const void *,char *,size_t);
bool client_overwrite_named(void *,const void *,char *,size_t);
}
