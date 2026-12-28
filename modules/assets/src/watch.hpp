#pragma once
#include "veingine/assets/file_metadata.hpp"
#include "veingine/assets/watch.hpp"

namespace veingine::assets::detail {
struct WatchRecord {
    FileMetadata snapshot;
    uint32_t slot;
    bool known;
};
// Separate storage, present only in opt-in servers. An admitted job owns a
// copy of any comparison, never a pointer into the mutable dense watch set.
struct WatchWork {
    FileMetadata snapshot;
    bool compare, observed, unchanged;
};
struct WatchState {
    WatchRecord *rows;
    uint32_t *index;
    WatchWork *jobs;
    uint32_t capacity, count, cursor;
    uint64_t submitted, unchanged;
};
// Exact allocation accounting, including optional dense rows, half-full index,
// and pending-job observations. No additional Slot/Metadata/Work fields.
bool watch_account(size_t &,uint32_t watches,uint32_t pending);
WatchState *watch_create(uint32_t watches,uint32_t pending);
void watch_destroy(WatchState *);
void watch_remove(AssetServer *,uint32_t slot);
inline WatchWork *watch_work(WatchState *s,uint32_t index){return s?&s->jobs[index]:nullptr;}
void watch_published(AssetServer *,uint32_t slot,const WatchWork *);
}
