#pragma once
#include "veingine/assets/pack.hpp"
#include "../path_picker/directory.hpp"
#include "veingine/threading/thread.hpp"
#include "veingine/threading/atomic.hpp"
namespace veingine::tools::viewer {
inline constexpr size_t package_path_capacity=path_picker::path_capacity;
// One bounded worker operation. All fields are owner-thread only except done,
// which publishes result. Keep the job at a stable address; the borrowed
// package outlives successful join.
enum class PackageAction {none,pack,unpack,verify,open,import_obj,export_obj};
struct PackageRequest {
    PackageAction action{};
    char root[package_path_capacity]{},manifest[package_path_capacity]{},path[package_path_capacity]{};
};
struct PackageJob {
    PackageRequest request{};
    const assets::AssetPack *pack{};
    assets::PackLimits limits{};
    threading::Thread thread{};
    assets::AssetError result{};
    threading::AtomicWord32 done{};
};
// Defaults are technical memory/path budgets. Shared by mount and pack job.
assets::PackLimits package_limits();
assets::AssetError package_job_start(PackageJob &,const PackageRequest &,const assets::AssetPack *);
inline bool package_job_active(const PackageJob &j){return j.thread.active;}
// Nonblocking; true only when the worker is joined and result available.
bool package_job_poll(PackageJob &,assets::AssetError *);
void package_job_join(PackageJob &);
const char *package_action_name(PackageAction);
}
