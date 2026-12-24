#pragma once
#include "package_job.hpp"
#include "veingine/ui/tree.hpp"
namespace veingine::tools::viewer {
struct View;
struct PackagePanel {
    ecs::EcsEntity body{},root{},manifest{},archive{},directory{},browse_root{},browse_manifest{},browse_archive{},browse_directory{},pack{},open{},unpack{},verify{},status{},mounted{},conversion{},mesh_source{},mesh_output{},browse_mesh_source{},browse_mesh_output{},import_obj{},export_obj{},conversion_status{};
    char source_path[package_path_capacity]{},manifest_path[package_path_capacity]{},archive_path[package_path_capacity]{},directory_path[package_path_capacity]{},mesh_source_path[package_path_capacity]{},mesh_output_path[package_path_capacity]{};
    char message[192]{"Select explicit paths; nothing is overwritten."};
    // Borrowed from current Mount; remains valid until next mount commit.
    const char *mounted_path{};
    PackageAction request{},last_action{};
    assets::AssetError last_result{};
    bool busy{},dirty=true;
};
bool package_panel_create(View &,ecs::EcsEntity parent,int order);
bool package_panel_sync(View &);
bool package_panel_input(View &);
bool conversion_panel_create(View &,ecs::EcsEntity parent,int order);
bool conversion_panel_input(View &);
PackageRequest package_panel_take(PackagePanel &);
void package_panel_result(PackagePanel &,PackageAction,assets::AssetError);
void package_panel_busy(PackagePanel &,PackageAction);
}
