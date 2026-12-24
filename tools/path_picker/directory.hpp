#pragma once
#include <pthread.h>
#include <stdint.h>
#include <stddef.h>
namespace veingine::tools::path_picker {
inline constexpr size_t path_capacity=4096,name_capacity=256;
enum class EntryKind:uint8_t {directory,file,symlink,other};
struct Entry {char name[name_capacity];EntryKind kind;};
struct Listing {char path[path_capacity]{};Entry *entries{};uint32_t count{};bool truncated{};};
struct DirectoryScan {
    char path[path_capacity]{};
    uint32_t limit{};
    pthread_t thread{};
    Listing result{};
    int error{};
    bool active{},done{};
};
// Converts a relative path against cwd; never resolves symlinks.
bool absolute_path(const char *,char out[path_capacity]);
// Pure lexical helpers; no IO. Valid names exclude path separators/control bytes.
bool name_valid(const char *);
bool join_path(const char *directory,const char *name,char out[path_capacity]);
bool parent_path(const char *absolute,char out[path_capacity]);
// Worker only opens the explicitly supplied directory using NO_SYMLINKS and
// reads a bounded snapshot of its direct children, never recursing.
int scan_start(DirectoryScan &,const char *path,uint32_t max_entries);
// Nonblocking. Success transfers listing ownership, failure leaves *out intact.
bool scan_poll(DirectoryScan &,Listing *out,int *error);
void scan_destroy(DirectoryScan &); // join outstanding scan, discard pending result
void listing_destroy(Listing &);
const Entry *listing_find(const Listing &,const char *name);
}
