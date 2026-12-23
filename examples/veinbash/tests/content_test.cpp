#include "content/content.hpp"
#include "asset_wait.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/server.hpp"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace veingine::examples::veinbash;
namespace {
void check(bool valid, const char *label, const char *error = "") {
    if (!valid) {
        fprintf(stderr, "Veinbash content: %s (%s)\n", label, error);
        exit(1);
    }
}
const ContentLimits limits{4096, 1 << 20, 4 << 20, 1 << 16, 1000000};
bool load(Content *c, const char *text, char *error, size_t capacity, const ContentLimits &l = limits) {
    return content_load(c, text, strlen(text), l, error, capacity);
}
constexpr char generated[] =
    "local resources,actors,buildings,starts={},{},{},{};"
    "for i=130,1,-1 do "
    " resources[#resources+1]={id='res:'..i,name='Resource '..i,unit_mass=i};"
    " actors[#actors+1]={id='actor:'..i,name='Actor '..i,mesh='units/'..i..'.mesh',hp=i,speed=1,radius=.5};"
    " buildings[#buildings+1]={id='building:'..i,name='Building "
    "'..i,mesh='b/'..i..'.mesh',hp=100,width=1,depth=1};"
    " starts[#starts+1]={id='start:'..i,building='building:'..i,x=i,z=0};"
    "end;"
    "local costs={}; for i=1,22500 do costs[i]=1 end;"
    "return "
    "{version=2,resources=resources,actors=actors,buildings=buildings,map={columns=150,rows=150,cell_size=2,"
    "costs=costs,starts=starts}"
    "}";
constexpr char minimal[] =
    "return "
    "{version=2,resources={},actors={},buildings={{id='hall',name='Hall',mesh='hall."
    "mesh',hp=100,width=4,depth=4}},"
    "map={columns=2,rows=2,cell_size=10,costs={1,1,1,1},starts={{id='start',building='hall',x=0,z=0}}}}";
void invalid(Content *c, const char *source, const char *label) {
    char error[256]{};
    const auto *old_strings = c->strings;
    const auto old_count = c->start_count;
    const auto old_bytes = c->allocated_bytes;
    check(!load(c, source, error, sizeof(error)) && *error, label, error);
    check(c->strings == old_strings && c->start_count == old_count && c->allocated_bytes == old_bytes,
          "failed load preserves old content");
}
} // namespace
int main(int argc, char **argv) {
    check(argc == 1 || argc == 3, "arguments: optional fixture root and key");
    char error[512]{};
    Content c{};
    check(load(&c, generated, error, sizeof(error)), "arbitrary generated definitions", error);
    check(c.resource_count == 130 && c.actor_count == 130 && c.building_count == 130 &&
              c.start_count == 130 && c.terrain.columns == 150 && c.terrain.rows == 150 &&
              c.terrain.cell_size == 2 && c.map_width == 300 && c.map_depth == 300 &&
              c.terrain.costs[22499] == 1,
          "no fixed 32-element definition cap");
    uint32_t resource = UINT32_MAX, actor = UINT32_MAX, building = UINT32_MAX, start = UINT32_MAX;
    check(content_find_resource(c, "res:42", &resource) && content_find_actor(c, "actor:42", &actor) &&
              content_find_building(c, "building:42", &building) &&
              content_find_start(c, "start:42", &start) && c.resources[resource].unit_mass == 42 &&
              c.actors[actor].hp == 42 && c.starts[start].building == building && c.starts[start].x == 42 &&
              !strcmp(c.buildings[building].mesh, "b/42.mesh"),
          "stable sorted keys and resolved dense IDs");
    check(resource != 42 && actor != 42 && c.allocated_bytes <= limits.max_host_bytes && c.strings,
          "IDs are indices not numeric name suffixes, persistent budget");
    uint32_t unchanged = 99;
    check(!content_find_actor(c, "unknown", &unchanged) && unchanged == 99, "missing key preserves output");
    {
        Content elevated{};
        constexpr char terrain[] =
            "return {version=2,resources={},actors={},buildings={{id='hall',name='Hall',mesh='hall.mesh',hp=1,width=1,depth=1}},"
            "map={columns=2,rows=1,cell_size=2,costs={1,1},heights={3,3,10,3,3,10},max_gradient=1,starts={{id='start',building='hall',x=-1,z=0}}}}";
        check(load(&elevated,terrain,error,sizeof(error)) && elevated.terrain.heights &&
              elevated.terrain.costs[0]==1 && elevated.terrain.costs[1]==0 &&
              elevated.terrain.max_gradient==1,"height schema and derived slope costs",error);
        invalid(&elevated,
            "return {version=2,resources={},actors={},buildings={},map={columns=1,rows=1,cell_size=1,costs={1},heights={0,0,0,0}}}",
            "heights require max_gradient");
        invalid(&elevated,
            "return {version=2,resources={},actors={},buildings={},map={columns=1,rows=1,cell_size=1,costs={1},heights={0,0,0},max_gradient=1}}",
            "malformed height count");
        invalid(&elevated,
            "return {version=2,resources={},actors={},buildings={},map={columns=1,rows=1,cell_size=1,costs={1},heights={0,0,0,0/0},max_gradient=1}}",
            "nonfinite height");
        content_destroy(&elevated);
    }
    {
        constexpr char object_source[] =
            "return {version=2,resources={},actors={},buildings={{id='hall',name='Hall',mesh='hall.mesh',hp=1,width=1,depth=1}},"
            "map={columns=4,rows=4,cell_size=2,costs={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},"
            "starts={{id='start',building='hall',x=-3,z=-3}},"
            "objects={{mesh='trees/one.mesh',x=1,z=1,yaw=.4,scale=2,width=.7,depth=.9},"
            "{mesh='plants/one.mesh',x=3,z=1,yaw=0,scale=1,width=0,depth=0}},"
            "paths={{x0=-3,z0=1,x1=3,z1=1,width=2,cost=1}}}}";
        Content layout{};
        check(load(&layout, object_source, error, sizeof(error)) && layout.object_count == 2 &&
                  layout.path_count == 1 && !strcmp(layout.objects[0].mesh, "trees/one.mesh") &&
                  layout.objects[0].width == .7f && layout.objects[0].scale == 2 &&
                  layout.objects[1].width == 0 && layout.paths[0].width == 2,
              "ordered map layout loaded", error);
        const auto *old_objects = layout.objects;
        const auto *old_paths = layout.paths;
        const char *prefix =
            "return {version=2,resources={},actors={},buildings={{id='hall',name='Hall',mesh='hall.mesh',hp=1,width=.4,depth=.4}},"
            "map={columns=2,rows=2,cell_size=2,costs={1,1,1,1},starts={{id='start',building='hall',x=-1,z=-1}},";
        const char *bad[]{
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=0,depth=1}}}}",
            "objects={{mesh='tree.mesh',x=1.9,z=0,yaw=0,scale=1,width=1,depth=1}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=0,width=0,depth=0}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0/0,scale=1,width=0,depth=0}}}}",
            "objects={{mesh='../tree.mesh',x=0,z=0,yaw=0,scale=1,width=0,depth=0}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=1,depth=1,harvest=false}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=1,depth=1,harvest={resource='wood',quantity=0,work_ns=1,interact_range=2}}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=1,depth=1,harvest={resource='wood',quantity=1.5,work_ns=1,interact_range=2}}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=1,depth=1,harvest={resource='wood',quantity=1,work_ns=0,interact_range=2}}}}}",
            "objects={{mesh='tree.mesh',x=0,z=0,yaw=0,scale=1,width=1,depth=1,harvest={resource='wood',quantity=1,work_ns=1,interact_range=-2}}}}}",
            "paths={{x0=0,z0=0,x1=0,z1=0,width=1,cost=1}}}}",
            "paths={{x0=0,z0=0,x1=1,z1=0,width=1,cost=0}}}}",
            "paths={{x0=0,z0=0,x1=1,z1=0,width=1,cost=65536}}}}"
        };
        char rejected[1024];
        for (const char *tail : bad) {
            const int n = snprintf(rejected, sizeof(rejected), "%s%s", prefix, tail);
            check(n > 0 && size_t(n) < sizeof(rejected), "fixture size");
            invalid(&layout, rejected, "invalid static object/path schema");
            check(layout.objects == old_objects && layout.paths == old_paths, "map layout rollback");
        }
        auto small = limits;
        small.max_entries = 4;
        check(!load(&layout, object_source, error, sizeof(error), small) &&
                  layout.objects == old_objects && layout.paths == old_paths,
              "objects and paths count against aggregate limits");
        content_destroy(&layout);
        check(!layout.objects && !layout.paths && !layout.object_count && !layout.path_count,
              "layout ownership destroyed");
    }
    invalid(&c, "return {version=7}", "unsupported format version");
    invalid(&c,
            "return "
            "{version=2,resources={},actors={},buildings={},map={columns=2,rows=2,cell_size=10,costs={1,1,1},"
            "starts={}}}",
            "terrain wrong length");
    invalid(&c,
            "return "
            "{version=2,resources={},actors={},buildings={},map={columns=1,rows=1,cell_size=10,costs={-1},"
            "starts={}}}",
            "negative terrain cost");
    invalid(&c,
            "return "
            "{version=2,resources={},actors={},buildings={},map={columns=1,rows=1,cell_size=0,costs={1},"
            "starts={}}}",
            "invalid cell size");
    invalid(&c,
            "return "
            "{version=2,resources={},actors={},buildings={{id='hall',name='Hall',mesh='hall.mesh',hp=100,"
            "width=4,depth=4}},map={columns=2,rows=2,cell_size=10,costs={1,1,1,0},starts={{id='start',"
            "building='hall',x=0,z=0}}}}",
            "start footprint crosses blocked terrain");

    invalid(&c,
            "return "
            "{version=2,resources={},actors={},buildings={},map={columns=1,rows=1,cell_size=10,costs={1},"
            "starts={}}}",
            "missing start site");
    invalid(&c,
            "return "
            "{version=2,resources={{id='r',name='R',unit_mass=1},{id='r',name='Duplicate',unit_mass=1}},"
            "actors={},buildings={{id='hall',name='Hall',mesh='hall.mesh',hp=100,width=4,depth=4}},map={"
            "columns=2,rows=2,cell_size=10,costs={1,1,1,1},starts={{id='start',building='hall',x=0,z=0}}}}",
            "duplicate definition key");
    invalid(&c,
            "return "
            "{version=2,resources={[2]={id='r',name='R',unit_mass=1}},actors={},buildings={},map={columns=1,"
            "rows=1,cell_size=10,costs={1},starts={}}}",
            "array hole");
    invalid(&c,
            "return "
            "{version=2,resources={},actors={},buildings={{id='hall',name='Hall',mesh='hall.mesh',hp=100,"
            "width=4,depth=4}},map={columns=2,rows=2,cell_size=10,costs={1,1,1,1},starts={{id='start',"
            "building='missing',x=0,z=0}}}}",
            "unknown start building reference");
    invalid(&c,
            "return "
            "{version=2,resources={},actors={},buildings={{id='hall',name='Hall',mesh='hall.mesh',hp=100,"
            "width=4,depth=4}},map={columns=2,rows=2,cell_size=10,costs={1,1,1,1},starts={{id='start',"
            "building='hall',x=9,z=0}}}}",
            "building footprint outside map");
    invalid(&c,
            "return "
            "{version=2,resources={{id='r',name='R',unit_mass=0/"
            "0}},actors={},buildings={},map={columns=1,rows=1,cell_size=10,costs={1},starts={}}}",
            "nonfinite numeric value");
    invalid(&c,
            "return "
            "{version=2,resources={{id='r',name='R',unit_mass='1'}},actors={},buildings={},map={columns=1,"
            "rows=1,cell_size=10,costs={1},starts={}}}",
            "numeric string rejected");
    invalid(&c,
            "return "
            "{version=2,resources={},actors={},buildings={{id='hall',name='Hall',mesh='../"
            "escape.mesh',hp=100,width=4,depth=4}},map={columns=2,rows=2,cell_size=10,costs={1,1,1,1},starts="
            "{{id='start',building='hall'"
            ",x=0,z=0}}}}",
            "unsafe resource path");
    invalid(&c,
            "return "
            "{version=2,resources={{id='r',name='R',unit_mass=1,unused=true}},actors={},buildings={},map={"
            "columns=1,rows=1,cell_size=10,costs={1},starts={}}}",
            "unknown property not silently ignored");
    invalid(&c,
            "return {version=2,resources={{id='bad "
            "id',name='R',unit_mass=1}},actors={},buildings={},map={columns=1,rows=1,cell_size=10,costs={1},"
            "starts={}}}",
            "invalid stable key");
    invalid(&c, "while true do end", "restricted instruction budget");
    const auto *old = c.strings;
    auto restricted = limits;
    restricted.max_entries = 2;
    check(!load(&c, generated, error, sizeof(error), restricted) && c.strings == old,
          "entry budget rollback");
    restricted = limits;
    restricted.max_host_bytes = 4;
    check(!load(&c, minimal, error, sizeof(error), restricted) && c.strings == old,
          "host memory budget rollback");
    check(load(&c, minimal, error, sizeof(error)) && !c.resource_count && !c.actor_count &&
              c.building_count == 1 && c.start_count == 1 && c.starts[0].building == 0,
          "transactional replacement with smaller content", error);
    content_destroy(&c);
    namespace assets = veingine::assets;
    auto *server = assets::asset_server_create(
        {nullptr, 4, 1, 2, 1, 128, limits.max_source_bytes, limits.max_host_bytes * 2, 256});
    assets::AssetTypeId type{};
    assets::AssetHandle handle{};
    assets::AssetInfo info{};
    check(server &&
              assets::asset_register(server, content_asset_loader(&limits), &type) == assets::ASSET_OK &&
              assets::asset_type_matches(server, type, content_asset_type_tag()) &&
              assets::asset_request_memory(server, type, "match.lua", 0, generated, sizeof(generated) - 1,
                                           &handle) == assets::ASSET_OK,
          "actual content AssetServer request");
    check(veinbash_test::wait_asset(server, handle, &info, 5000), "memory content completion");
    const auto *resident = assets::asset_get(server, assets::TypedAssetHandle<Content>{handle, type});
    check(resident && resident->actor_count == 130 && resident->start_count == 130 &&
              assets::asset_stats(server).payload_bytes >= resident->allocated_bytes,
          "arena-owned Lua content published by worker");
    // Bad Lua reload must keep the original immutable arena and revision.
    resident = nullptr;
    const char malformed[] = "return {}";
    check(assets::asset_reload_memory(server, handle, malformed, sizeof(malformed) - 1) == assets::ASSET_OK,
          "queue malformed content reload");
    check(veinbash_test::wait_asset(server, handle, &info, 5000), "failed reload completion");
    resident = assets::asset_get(server, assets::TypedAssetHandle<Content>{handle, type});
    check(resident && resident->actor_count == 130 &&
              assets::asset_info(server, handle, &info) == assets::ASSET_OK && info.revision == 1 &&
              info.error.status == assets::ASSET_DECODE,
          "failed reload preserved content revision");
    resident = nullptr;
    check(assets::asset_release(server, handle) == assets::ASSET_OK &&
              !assets::asset_stats(server).payload_bytes,
          "all resident definition allocations reclaimed with final lease");
    assets::asset_server_destroy(server);

    // Disk integration with real native geometry at the path referred to by
    // this fixture. Content itself validates keys; the resource server resolves
    // the actual file separately, never from inside the Lua decode callback.
    char directory[] = "/tmp/veinbash-disk-fixture-XXXXXX";
    check(mkdtemp(directory), "disk fixture root");
    const int root = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    check(root >= 0, "disk fixture descriptor");
    const int lua_file = openat(root, "match.lua", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    check(lua_file >= 0 && write(lua_file, minimal, sizeof(minimal) - 1) == ssize_t(sizeof(minimal) - 1) &&
              close(lua_file) == 0,
          "disk scenario file");
    const assets::MeshVertex vertices[]{{{0, 0, 0}, {1, 1, 1}, {0, 1, 0}},
                                        {{0, 0, 1}, {1, 1, 1}, {0, 1, 0}},
                                        {{1, 0, 0}, {1, 1, 1}, {0, 1, 0}}};
    uint8_t bytes[16 + sizeof(vertices)]{};
    check(assets::mesh_asset_encode(bytes, sizeof(bytes), vertices, 3, 1, nullptr, 0, false),
          "native fixture geometry");
    const int mesh_file = openat(root, "hall.mesh", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    check(mesh_file >= 0 && write(mesh_file, bytes, sizeof(bytes)) == ssize_t(sizeof(bytes)) &&
              close(mesh_file) == 0,
          "disk native mesh file");
    server = assets::asset_server_create(
        {directory, 4, 2, 2, 1, 128, limits.max_source_bytes, limits.max_host_bytes * 2, 256});
    assets::AssetTypeId mesh_type{};
    check(server &&
              assets::asset_register(server, content_asset_loader(&limits), &type) == assets::ASSET_OK &&
              assets::asset_register(server, assets::mesh_source_loader(true), &mesh_type) ==
                  assets::ASSET_OK &&
              assets::asset_request(server, type, "match.lua", 0, &handle) == assets::ASSET_OK,
          "confined disk content request");
    check(veinbash_test::wait_asset(server, handle, &info, 5000), "disk content completion");
    resident = assets::asset_get(server, assets::TypedAssetHandle<Content>{handle, type});
    check(resident && resident->start_count == 1 && resident->building_count == 1, "disk content ready");
    // Copy the path as needed before any pump; request consumes the path
    // immediately. Never retain a raw payload pointer through publication.
    assets::AssetHandle mesh_handle{};
    check(assets::asset_request(server, mesh_type, resident->buildings[resident->starts[0].building].mesh, 0,
                                &mesh_handle) == assets::ASSET_OK,
          "actual referenced mesh request");
    resident = nullptr;
    check(veinbash_test::wait_asset(server, mesh_handle, &info, 5000), "disk mesh completion");
    const auto *mesh =
        assets::asset_get(server, assets::TypedAssetHandle<assets::MeshData>{mesh_handle, mesh_type});
    check(mesh && mesh->count == 3 && mesh->bounds_max[0] == 1 && mesh->bounds_max[2] == 1,
          "actual fixture geometry ready");
    check(assets::asset_release(server, mesh_handle) == assets::ASSET_OK &&
              assets::asset_release(server, handle) == assets::ASSET_OK &&
              !assets::asset_stats(server).payload_bytes,
          "disk fixture resources released");
    check(mkfifoat(root, "blocked.lua", 0600) == 0 &&
              assets::asset_request(server, type, "blocked.lua", 0, &handle) == assets::ASSET_OK,
          "FIFO request queued");
    check(veinbash_test::wait_asset(server, handle, &info, 5000), "FIFO completion");
    check(!assets::asset_stats(server).pending && !assets::asset_get(server, handle, type) &&
              assets::asset_info(server, handle, &info) == assets::ASSET_OK &&
              info.error.status == assets::ASSET_IO &&
              assets::asset_release(server, handle) == assets::ASSET_OK,
          "FIFO rejected without blocking");
    assets::asset_server_destroy(server);
    check(unlinkat(root, "blocked.lua", 0) == 0, "FIFO fixture cleanup");
    check(unlinkat(root, "match.lua", 0) == 0 && unlinkat(root, "hall.mesh", 0) == 0 && close(root) == 0 &&
              rmdir(directory) == 0,
          "disk fixture cleanup");
    if (argc == 3) {
        server = assets::asset_server_create(
            {argv[1], 2, 1, 1, 1, 128, limits.max_source_bytes, limits.max_host_bytes * 2, 256});
        check(server &&
                  assets::asset_register(server, content_asset_loader(&limits), &type) == assets::ASSET_OK &&
                  assets::asset_request(server, type, argv[2], 0, &handle) == assets::ASSET_OK &&
                  veinbash_test::wait_asset(server, handle, &info, 5000) && info.state == assets::ASSET_READY,
              "shipped fixture through confined AssetServer");
        resident = assets::asset_get(server, assets::TypedAssetHandle<Content>{handle, type});
        check(resident && resident->start_count > 0, "fixture defines start candidates");
        resident = nullptr;
        check(assets::asset_release(server, handle) == assets::ASSET_OK, "fixture release");
        assets::asset_server_destroy(server);
    }
    check(!c.strings && !c.allocated_bytes && !c.start_count, "content release");
    puts("Veinbash content: dynamic Lua definitions, sorted references, bounds, limits and rollback passed");
}
