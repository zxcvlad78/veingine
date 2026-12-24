#pragma once
#include "veingine/assets/pack.hpp"
#include "../path_picker/directory.hpp"
#include <pthread.h>
namespace veingine::tools::viewer {
inline constexpr size_t package_path_capacity=path_picker::path_capacity;
// One bounded worker operation. All fields are owner-thread only except done,
// which publishes result; the borrowed package outlives the joined job.
enum class PackageAction {none,pack,unpack,verify,open,import_obj,export_obj};
struct PackageRequest {
    PackageAction action{};
    char root[package_path_capacity]{},manifest[package_path_capacity]{},path[package_path_capacity]{};
};
struct PackageJob {
    PackageRequest request{};
    const assets::AssetPack *pack{};
    assets::PackLimits limits{};
    pthread_t thread{};
    assets::AssetError result{};
    bool active{},done{};
};
// Defaults are technical memory/path budgets. Shared by mount and pack job.
assets::PackLimits package_limits();
assets::AssetError package_job_start(PackageJob &,const PackageRequest &,const assets::AssetPack *);
// Nonblocking; true only when the worker is joined and result available.
bool package_job_poll(PackageJob &,assets::AssetError *);
void package_job_join(PackageJob &);
const char *package_action_name(PackageAction);
}
