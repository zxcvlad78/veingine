#include "content/economy_content.hpp"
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
constexpr char content[] = "return {version=3,prefabs={{id='wood',components={identity={name='Wood'},item_mass={unit_mass=2}}},\n"
    "{id='tool',components={identity={name='Tool'},item_mass={unit_mass=1}}},\n"
    "{id='board',components={identity={name='Board'},item_mass={unit_mass=1}}},\n"
    "{id='worker',components={identity={name='Worker'},mesh={key='worker.mesh'},health={hp=1},motion={speed=1,radius=.2}}},\n"
    "{id='mill',components={identity={name='Mill'},mesh={key='mill.mesh'},health={hp=1},footprint={width=2,depth=2}}}},map={columns=4,rows=4,cell"
    "_size=10,costs={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},objects={{mesh='tree.mesh',x=15,z=5,yaw=.5,scale=1.2,width=1,depth=1,harvest={resource='woo"
    "d',required_tool='tool',quantity=7,work_ns=1000000000,interact_range=3}}},starts={{id='start',building='mill',x=0,z=0}}}}";
constexpr char economy[] =
    "return {version=1,blocked_retry_ns=1500000000,handling_ns=1000000000,tools={{resource='tool'}},"
    "actors={{actor='worker',capacity_units=5,capacity_kg=9,equipped_tool='tool'}},"
    "buildings={{building='mill',capacity_units=20,capacity_kg=40,access_x=2,access_z=0,interact_range=1}},"
    "deposits={{id='oak',resource='wood',required_tool='tool',quantity=100,work_ns=1200000000,x=5,z=5,"
    "interact_range=1}},"
    "recipes={{id='cut',building='mill',duration_ns=2000000000,inputs={{resource='wood',quantity=1}},"
    "outputs={{resource='board',quantity=2}}}},"
    "recruitments={{id='train',building='mill',actor='worker',duration_ns=3000000000,"
    "inputs={{resource='wood',quantity=2}}}}}";
const ContentLimits limits{4096, 1 << 20, 4 << 20, 1 << 16, 8000000};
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
              d.deposit_count==2&&d.deposits[0].object_index==UINT32_MAX&&d.deposits[1].object_index==0&&
              d.deposits[1].resource==wood&&d.deposits[1].required_tool==tool&&d.deposits[1].quantity==7&&
              d.deposits[1].x==15&&d.deposits[1].z==5&&d.deposits[1].interact_range==3&&
              d.recipes[0].inputs[0].resource == wood && d.recipes[0].outputs[0].resource == board &&
              d.recipes[0].outputs[0].quantity == 2 && d.recruitment_count == 1 && d.blocked_retry_ns == 1500000000ULL && d.handling_ns==1000000000ULL &&
              d.recruitments[0].building == 0 && d.recruitments[0].actor == 0 &&
              d.recruitments[0].duration_ns == 3000000000ULL && d.recruitments[0].input_count == 1 &&
              d.recruitments[0].inputs[0].resource == wood && d.recruitments[0].inputs[0].quantity == 2,
          "dense resolved fields");
    const auto *old = d.deposits;
    check(!economy_resolve(*raw, c, &d, 1, error, sizeof(error)) && d.deposits == old,
          "budget failure atomic");
    economy_definitions_destroy(&d);
    check(a::asset_release(server, h) == a::ASSET_OK, "release valid schema");
    const char *invalid[] = {
        "return {version=1,handling_ns=-1,tools={},actors={},buildings={},deposits={},recipes={}}",
        "return {version=1,handling_ns=0.5,tools={},actors={},buildings={},deposits={},recipes={}}",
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
        "ns=0,inputs={},outputs={}}}}",
        "return {version=1,tools={},actors={},buildings={},deposits={},recipes={},recruitments=false}",
        "return {version=1,tools={},actors={},buildings={},deposits={},recipes={},recruitments={{id='r',"
        "building='mill',actor='worker',duration_ns=0,inputs={{resource='wood',quantity=1}}}}}",
        "return {version=1,tools={},actors={},buildings={},deposits={},recipes={},recruitments={{id='r',"
        "building='mill',actor='worker',duration_ns=1,inputs={}}}}",
        "return {version=1,tools={},actors={},buildings={},deposits={},recipes={},recruitments={{id='r',"
        "building='mill',actor='worker',duration_ns=1,inputs={{resource='wood',quantity=1},{resource='wood',quantity=1}}}}}",
        "local r={id='r',building='mill',actor='worker',duration_ns=1,inputs={{resource='wood',quantity=1}}} "
        "return {version=1,tools={},actors={},buildings={},deposits={},recipes={},recruitments={r,r}}"};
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
    // Structurally well-formed recruitment definitions with impossible
    // references or storage requirements must fail resolution atomically.
    const char prefix[]="return {version=1,tools={},actors={{actor='worker',capacity_units=5,capacity_kg=9}},"
        "buildings={{building='mill',capacity_units=20,capacity_kg=40,access_x=2,access_z=0,interact_range=1}},"
        "deposits={},recipes={},recruitments={";
    const char *bad_recruitments[]={
        "{id='r',building='missing',actor='worker',duration_ns=1,inputs={{resource='wood',quantity=1}}}",
        "{id='r',building='mill',actor='missing',duration_ns=1,inputs={{resource='wood',quantity=1}}}",
        "{id='r',building='mill',actor='worker',duration_ns=1,inputs={{resource='missing',quantity=1}}}",
        "{id='r',building='mill',actor='worker',duration_ns=1,inputs={{resource='wood',quantity=21}}}"};
    for(const char *entry:bad_recruitments){
        char source[1024]{};
        const int n=snprintf(source,sizeof(source),"%s%s}}",prefix,entry);
        check(n>0&&size_t(n)<sizeof(source),"invalid recruitment fixture fits");
        raw=load(server,type,"invalid-recruit.lua",source,&h,&info);
        check(raw&&info.state==a::ASSET_READY&&!economy_resolve(*raw,c,&d,1<<20,error,sizeof(error))&&
              !d.allocated_bytes&&!d.recruitments,"reject impossible recruitment without publishing");
        check(a::asset_release(server,h)==a::ASSET_OK&&!a::asset_stats(server).payload_bytes,"recruitment asset reclaim");
    }
    // Individually representable Lua quantities can sum to a mass whose
    // last kilogram disappears in binary64, but not the ledger's canonical
    // wider sum. Reject a recipe which could never actually fit its store.
    const char *heavy =
        "return {version=1,tools={{resource='tool'}},actors={{actor='worker',capacity_units=5,capacity_kg=9}},"
        "buildings={{building='mill',capacity_units=9007199254740991,capacity_kg=9007199254740992,"
        "access_x=2,access_z=0,interact_range=1}},deposits={},recipes={{id='overflow',building='mill',duration_ns=1,"
        "inputs={{resource='board',quantity=1},{resource='wood',quantity=4503599627370496}},"
        "outputs={{resource='tool',quantity=1}}}}}";
    raw=load(server,type,"heavy.lua",heavy,&h,&info);
    check(raw&&info.state==a::ASSET_READY&&!economy_resolve(*raw,c,&d,1<<20,error,sizeof(error))&&
          !d.allocated_bytes,"reject recipe exceeding exact mass by one kilogram");
    check(a::asset_release(server,h)==a::ASSET_OK&&!a::asset_stats(server).payload_bytes,"heavy recipe asset reclaim");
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
        check(d.deposit_count==authored->object_count&&raw->deposit_count==0&&d.deposit_count>0,
              "every authored map object is a real finite harvest source, no duplicate standalone piles");
        for(uint32_t i=0;i<d.deposit_count;++i)
            check(d.deposits[i].object_index==i&&d.deposits[i].quantity>0,"one source per actual authored object");
        economy_definitions_destroy(&d);
        check(a::asset_release(server, h) == a::ASSET_OK && a::asset_release(server, ch) == a::ASSET_OK,
              "authored release");
    }
    a::asset_server_destroy(server);
    puts("economy content tests passed");
}
