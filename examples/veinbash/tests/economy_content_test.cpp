#include "../economy_content.hpp"
#include "asset_wait.hpp"
#include "veingine/assets/server.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace veingine::examples::veinbash;
namespace a = veingine::assets;
namespace {
void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "economy content: %s\n", label);
        exit(1);
    }
}
constexpr char content[] = "return {version=2,resources={{id='wood',name='Wood',unit_mass=2},"
                           "{id='tool',name='Tool',unit_mass=1},{id='board',name='Board',unit_mass=1}},"
                           "actors={{id='worker',name='Worker',mesh='worker.mesh',hp=1,speed=1,radius=.2}},"
                           "buildings={{id='mill',name='Mill',mesh='mill.mesh',hp=1,width=2,depth=2}},"
                           "map={columns=4,rows=4,cell_size=10,costs={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},"
                           "starts={{id='start',building='mill',x=0,z=0}}}}";
constexpr char economy[] =
    "return {version=1,tools={{resource='tool'}},"
    "actors={{actor='worker',capacity_units=5,capacity_kg=9,equipped_tool='tool'}},"
    "buildings={{building='mill',capacity_units=20,capacity_kg=40,access_x=2,access_z=0,interact_range=1}},"
    "deposits={{id='oak',resource='wood',required_tool='tool',quantity=100,work_ns=1200000000,x=5,z=5,"
    "interact_range=1}},"
    "recipes={{id='cut',building='mill',duration_ns=2000000000,inputs={{resource='wood',quantity=1}},"
    "outputs={{resource='board',quantity=2}}}}}";
const ContentLimits limits{4096, 1 << 20, 4 << 20, 1 << 16, 2000000};
const EconomyContent *load(a::AssetServer *server, a::AssetTypeId type, const char *key, const char *text,
                           a::AssetHandle *h, a::AssetInfo *info) {
    check(a::asset_request_memory(server, type, key, 0, text, strlen(text), h) == a::ASSET_OK, "request");
    check(veinbash_test::wait_asset(server, *h, info, 5000), "decode timeout");
    return a::asset_get(server, a::TypedAssetHandle<EconomyContent>{*h, type});
}
} // namespace
int main(int argc, char **argv) {
    check(argc == 1 || argc == 2, "optional scenario root");
    a::AssetConfig cfg{argc == 2 ? argv[1] : nullptr, 16, 2, 2, 1, 256, 1 << 20, 2 << 20, 4096};
    auto *server = a::asset_server_create(cfg);
    check(server, "server");
    a::AssetTypeId type{};
    check(a::asset_register(server, economy_content_asset_loader(&limits), &type) == a::ASSET_OK &&
              a::asset_type_matches(server, type, economy_content_type_tag()),
          "loader type");
    Content c{};
    char error[256]{};
    check(content_load(&c, content, strlen(content), limits, error, sizeof(error)), "fixture Content");
    a::AssetHandle h{};
    a::AssetInfo info{};
    auto *raw = load(server, type, "economy.lua", economy, &h, &info);
    check(raw && info.state == a::ASSET_READY, "decode valid schema");
    EconomyDefinitions d{};
    check(economy_resolve(*raw, c, &d, 1 << 20, error, sizeof(error)), "resolve valid schema");
    uint32_t wood, tool, board;
    check(content_find_resource(c, "wood", &wood) && content_find_resource(c, "tool", &tool) &&
              content_find_resource(c, "board", &board),
          "resource lookup");
    check(d.actor_count == 1 && d.actors[0].equipped_tool == tool && d.deposits[0].resource == wood &&
              d.deposits[0].required_tool == tool && d.deposits[0].quantity == 100 &&
              d.recipes[0].inputs[0].resource == wood && d.recipes[0].outputs[0].resource == board &&
              d.recipes[0].outputs[0].quantity == 2,
          "dense resolved fields");
    const auto *old = d.deposits;
    check(!economy_resolve(*raw, c, &d, 1, error, sizeof(error)) && d.deposits == old,
          "budget failure atomic");
    economy_definitions_destroy(&d);
    check(a::asset_release(server, h) == a::ASSET_OK, "release valid schema");
    const char *invalid[] = {
        "return "
        "{version=1,tools={{resource='tool',unknown=1}},actors={},buildings={},deposits={},recipes={}}",
        "return "
        "{version=1,tools={{resource='tool'},{resource='tool'}},actors={},buildings={},deposits={},recipes={}"
        "}",
        "return "
        "{version=1,tools={},actors={},buildings={},deposits={{id='oak',resource='wood',quantity=-1,work_ns="
        "1,x=0,z=0,interact_range=1}},recipes={}}",
        "return "
        "{version=1,tools={},actors={},buildings={},deposits={},recipes={{id='cut',building='mill',duration_"
        "ns=0,inputs={},outputs={}}}}"};
    for (const char *text : invalid) {
        check(!load(server, type, "invalid.lua", text, &h, &info) && info.state == a::ASSET_FAILED,
              "reject malformed schema");
        check(a::asset_release(server, h) == a::ASSET_OK, "failed release");
    }
    const char *badref =
        "return {version=1,tools={{resource='missing'}},actors={},buildings={},deposits={},recipes={}}";
    raw = load(server, type, "badref.lua", badref, &h, &info);
    check(raw && !economy_resolve(*raw, c, &d, 1 << 20, error, sizeof(error)) && !d.allocated_bytes,
          "cross-reference rejects");
    check(a::asset_release(server, h) == a::ASSET_OK && !a::asset_stats(server).payload_bytes,
          "asset reclaim");
    content_destroy(&c);
    if (argc == 2) {
        a::AssetTypeId ct{};
        a::AssetHandle ch{};
        check(a::asset_register(server, content_asset_loader(&limits), &ct) == a::ASSET_OK &&
                  a::asset_request(server, ct, "veinbash.lua", 0, &ch) == a::ASSET_OK &&
                  a::asset_request(server, type, "economy.lua", 0, &h) == a::ASSET_OK,
              "authored request");
        check(veinbash_test::wait_asset(server, ch, &info, 5000) && info.state == a::ASSET_READY &&
                  veinbash_test::wait_asset(server, h, &info, 5000) && info.state == a::ASSET_READY,
              "authored loaded");
        auto *authored = a::asset_get(server, a::TypedAssetHandle<Content>{ch, ct});
        raw = a::asset_get(server, a::TypedAssetHandle<EconomyContent>{h, type});
        check(authored && raw && economy_resolve(*raw, *authored, &d, 1 << 20, error, sizeof(error)), error);
        check(d.deposit_count > 0, "authored finite deposits");
        economy_definitions_destroy(&d);
        check(a::asset_release(server, h) == a::ASSET_OK && a::asset_release(server, ch) == a::ASSET_OK,
              "authored release");
    }
    a::asset_server_destroy(server);
    puts("economy content tests passed");
}
