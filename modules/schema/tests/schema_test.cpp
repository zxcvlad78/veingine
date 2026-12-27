#include "veingine/schema/schema.hpp"
#include <fcntl.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace veingine::schema;
namespace ecs = veingine::ecs;
namespace {
void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "schema: %s\n", label);
        exit(1);
    }
}
struct Values {
    float a;
    double b;
    int32_t c;
    uint32_t d;
    int64_t e;
    uint64_t f;
    bool g;
    char h[24];
};
constexpr Property properties[] = {{"a", "Float", PropertyType::f32, offsetof(Values, a), 0},
                                   {"b", "Double", PropertyType::f64, offsetof(Values, b), 0},
                                   {"c", "Signed32", PropertyType::i32, offsetof(Values, c), 0},
                                   {"d", "Unsigned32", PropertyType::u32, offsetof(Values, d), 0},
                                   {"e", "Signed64", PropertyType::i64, offsetof(Values, e), 0},
                                   {"f", "Unsigned64", PropertyType::u64, offsetof(Values, f), 0},
                                   {"g", "Flag", PropertyType::boolean, offsetof(Values, g), 0},
                                   {"h", "Text", PropertyType::text, offsetof(Values, h), 24}};
constexpr Schema schema{
    "test", "Test", properties, nullptr, {sizeof(Values), alignof(Values), ecs::ECS_ARCHETYPE}, 8, false};
void property_tests() {
    check(schema_valid(schema), "valid schema");
    Schema bad = schema;
    Property copy[8];
    memcpy(copy, properties, sizeof(copy));
    bad.properties = copy;
    copy[1].key = copy[0].key;
    check(!schema_valid(bad), "duplicate key");
    copy[1] = properties[1];
    copy[1].offset = copy[0].offset;
    check(!schema_valid(bad), "overlap");
    copy[1] = properties[1];
    copy[7].offset = SIZE_MAX;
    check(!schema_valid(bad), "offset overflow");
    copy[7] = properties[7];
    copy[7].text_capacity = SIZE_MAX;
    check(!schema_valid(bad), "width overflow");
    copy[7] = properties[7];
    copy[1].type = static_cast<PropertyType>(255);
    check(!schema_valid(bad), "invalid property type");
    copy[1] = properties[1];
    bad.storage.alignment = 3;
    check(!schema_valid(bad), "invalid alignment");
    Values defaults{};
    bad = schema;
    bad.initial = &defaults;
    check(schema_valid(bad), "valid default payload");
    defaults.a = INFINITY;
    check(!schema_valid(bad), "reject nonfinite default");
    defaults.a = 0;
    memset(defaults.h, 'x', sizeof(defaults.h));
    check(!schema_valid(bad), "reject unterminated default text");
    memset(defaults.h, 0, sizeof(defaults.h));
    defaults.h[0] = char(0xff);
    check(!schema_valid(bad), "reject invalid UTF-8 default");
    defaults.h[0] = 0;
    const unsigned char invalid_bool = 2;
    memcpy(&defaults.g, &invalid_bool, 1);
    check(!schema_valid(bad), "reject malformed default boolean");
    const char *valid[] = {
        "1.25e-3", "-0",    "-2147483648", "4294967295", "-9223372036854775808", "18446744073709551615",
        "true",    "Привет"};
    Values v{}, restored{};
    for (size_t i = 0; i < sizeof(properties) / sizeof(*properties); ++i) {
        char text[128];
        check(property_parse(properties[i], &v, valid[i]) &&
                  property_format(properties[i], &v, text, sizeof(text)) &&
                  property_parse(properties[i], &restored, text),
              "exact property roundtrip");
    }
    check(!memcmp(&v, &restored, sizeof(v)) && signbit(v.b) && v.f == UINT64_MAX && v.e == INT64_MIN,
          "roundtrip bits and integer range");
    const struct {
        size_t index;
        const char *text;
    } invalid[] = {{0, "nan"},
                   {0, "inf"},
                   {0, "0x1p2"},
                   {0, "1e"},
                   {0, " 1"},
                   {0, "1,5"},
                   {0, "1e100"},
                   {1, "1e-10000"},
                   {2, "2147483648"},
                   {2, "-2147483649"},
                   {3, "-1"},
                   {3, "4294967296"},
                   {4, "-9223372036854775809"},
                   {5, "18446744073709551616"},
                   {5, "+ "},
                   {6, "1"},
                   {7, "123456789012345678901234"},
                   {7, "\xc0\xaf"},
                   {7, "\xed\xa0\x80"},
                   {7, "\xf4\x90\x80\x80"},
                   {7, "bad\nline"}};
    for (auto item : invalid) {
        check(!property_parse(properties[item.index], &v, item.text) && !memcmp(&v, &restored, sizeof(v)),
              "invalid input leaves all component bytes unchanged");
    }
    v.a = FLT_TRUE_MIN;
    v.b = DBL_TRUE_MIN;
    for (unsigned i = 0; i < 2; ++i) {
        char text[128];
        check(property_format(properties[i], &v, text, sizeof(text)) &&
                  property_parse(properties[i], &restored, text),
              "subnormal roundtrip");
    }
    check(v.a == restored.a && v.b == restored.b, "subnormal preserved");
    v.a = INFINITY;
    char small[2] = "x";
    check(!property_format(properties[0], &v, small, sizeof(small)) && !strcmp(small, "x"),
          "reject nonfinite format transactionally");
    check(!property_format(properties[5], &v, small, sizeof(small)) && !strcmp(small, "x"),
          "output capacity transactionally");
    unsigned char corrupted = 2;
    memcpy(&v.g, &corrupted, 1);
    check(!property_format(properties[6], &v, small, sizeof(small)),
          "invalid boolean representation rejected");
    memset(v.h, 'a', sizeof(v.h));
    check(!property_format(properties[7], &v, small, sizeof(small)), "unterminated text rejected");
}
static bool aligned_native_value(const void *p){return *static_cast<const uint64_t *>(p)==17;}
struct alignas(128) AlignedDefault {uint64_t value;};
static bool aligned_zero_default(const void *p){
    return p&&uintptr_t(p)%alignof(AlignedDefault)==0&&static_cast<const AlignedDefault *>(p)->value==0;
}
void native_alignment_tests(){
    const Property zero_field{"value","Value",PropertyType::u64,offsetof(AlignedDefault,value),0};
    const Schema zero{"aligned.zero","Aligned zero default",&zero_field,nullptr,
        {sizeof(AlignedDefault),alignof(AlignedDefault),ecs::ECS_SPARSE},1,false,aligned_zero_default};
    check(schema_valid(zero)&&schema_default_valid(zero),"zero implicit default is actually over-aligned");
    const uint64_t initial=17;
    const Property field{"value","Value",PropertyType::u64,0,0};
    const Schema native{"aligned","Aligned fixture",&field,&initial,{sizeof(uint64_t),alignof(uint64_t),ecs::ECS_SPARSE},1,false,aligned_native_value};
    alignas(uint64_t) unsigned char storage[sizeof(uint64_t)+1]{};
    memcpy(storage+1,&initial,sizeof(initial));
    check(schema_valid(native)&&schema_value_valid(native,&initial)&&
          !schema_value_valid(native,storage+1),"reject misaligned native storage before domain validator");
}
void asset_reference_tests(){
    struct Ref { char path[64]; };
    const Property plain{"path","Path",PropertyType::text,0,sizeof(Ref::path)};
    Property typed=plain;typed.asset_kind="mesh.geometry";
    Schema legacy{"reference","Reference",&plain,nullptr,{sizeof(Ref),alignof(Ref),ecs::ECS_SPARSE},1,false};
    Schema current=legacy;current.properties=&typed;
    check(schema_valid(current)&&schema_wire_signature(current)==schema_wire_signature(legacy),
          "typed affinity preserves existing text wire layout and signature");
    auto versioned=current;versioned.version=2;
    check(schema_wire_signature(versioned)!=schema_wire_signature(current),"semantic version changes signature");
    Ref value{},prior{};
    check(property_asset_path_valid(typed,"assets/Камень.obj")&&property_parse(typed,&value,"assets/Камень.obj"),
          "normalized UTF-8 typed reference");
    prior=value;
    const char *bad[]{"/abs","../a","a/../b","./a","a//b","a/","C:a","a\\b","a/./b","a\n"};
    for(const char *path:bad)
        check(!property_asset_path_valid(typed,path)&&!property_parse(typed,&value,path)&&!memcmp(&value,&prior,sizeof(value)),
              "invalid path rejected transactionally");
    check(property_asset_path_valid(typed,"")&&property_parse(typed,&value,""),"empty asset reference unassigned");
    check(!property_asset_path_valid(plain,"asset.obj"),"plain text is not an asset reference");
    Ref old{};uint8_t wire[sizeof(Ref)]{};
    check(property_parse(plain,&old,"a/../b")&&schema_wire_encode(legacy,&old,wire,sizeof(wire))&&
          !schema_wire_decode(current,wire,sizeof(wire),&prior)&&!strcmp(prior.path,"assets/Камень.obj"),
          "typed wire path validation rejects aliases before mutation");
    current.initial=&old;
    check(!schema_valid(current)&&!schema_value_valid(current,&old),"typed default/native value validation");
    typed.asset_kind="wrong kind";
    current.initial=nullptr;
    check(!schema_valid(current),"invalid resource kind rejected");
    typed=plain;typed.type=PropertyType::u64;typed.text_capacity=0;typed.asset_kind="mesh";
    check(!schema_valid(current),"numeric property cannot carry asset affinity");
}
void write_file(const char *path, const char *data, size_t size) {
    FILE *f = fopen(path, "wb");
    check(f && fwrite(data, 1, size, f) == size && fclose(f) == 0, "write test schema");
}
void file_tests() {
    char dir[] = "/tmp/veingine-schema-XXXXXX";
    check(mkdtemp(dir), "temp directory");
    char path[128];
    snprintf(path, sizeof(path), "%s/project.schema", dir);
    constexpr char data[] = "# comment\r\nveingine-schema\t1\r\n"
                            "component\tconfig\tMy configuration\tsparse\toptional\t2\n"
                            "field\tflag\tFlag\tboolean\ttrue\n"
                            "field\tvalue\tValue\tu64\t18446744073709551615\n"
                            "field\tname\tИмя\ttext:32\tПример\n"
                            "field\tempty\tEmpty\ttext:1\t\n"
                            "field\tmodel\tModel\tasset:mesh:64\tmodels/example.obj\n"
                            "end\n"
                            "component\ttag\tTag\tarchetype\trequired\nend";
    write_file(path, data, sizeof(data) - 1);
    char error[256]{};
    auto *f = schema_file_load(path, error, sizeof(error));
    if (!f)
        fprintf(stderr, "%s\n", error);
    uint32_t n = 0;
    const Schema *s = schema_file_data(f, &n);
    check(f && n == 2 && s && schema_valid(s[0]) && schema_valid(s[1]), "external field and tag schemas");
    check(s[0].properties[1].offset % alignof(uint64_t) == 0 && s[0].storage.alignment == alignof(uint64_t) &&
              s[0].storage.storage == ecs::ECS_SPARSE && s[1].required && !s[1].storage.size &&
              s[1].storage.alignment == 1 && !s[1].initial,
          "computed layout and tag semantics");
    char value[64];
    check(property_format(s[0].properties[1], s[0].initial, value, sizeof(value)) &&
              !strcmp(value, "18446744073709551615") &&
              property_format(s[0].properties[2], s[0].initial, value, sizeof(value)) &&
              !strcmp(value, "Пример") &&
              property_format(s[0].properties[3], s[0].initial, value, sizeof(value)) && !*value,
          "external defaults");
    check(s[0].version==2&&s[0].properties[4].asset_kind&&!strcmp(s[0].properties[4].asset_kind,"mesh")&&
          property_format(s[0].properties[4],s[0].initial,value,sizeof(value))&&!strcmp(value,"models/example.obj"),
          "file asset kind and explicit semantic version");
    schema_file_destroy(f);
    char alias[128];
    snprintf(alias, sizeof(alias), "%s/project-alias.schema", dir);
    check(!symlink("project.schema", alias), "caller-selected schema symlink");
    f = schema_file_load(alias, error, sizeof(error));
    check(f, "direct schema symlink accepted");
    schema_file_destroy(f);
    check(!unlink(alias), "schema alias cleanup");
    const char *bad[] = {
        "veingine-schema\t2\n",
        "veingine-schema\t1\ncomponent\tx\tX\tsparse\toptional\t0\nend\n",
        "veingine-schema\t1\ncomponent\tx\tX\tsparse\toptional\nfield\ty\tY\tasset::16\tx\nend\n",
        "veingine-schema\t1\ncomponent\tx\tX\tsparse\toptional\nfield\ty\tY\tasset:mesh:16\t../x\nend\n",
        "veingine-schema\t1\ncomponent\tx\tX\tsparse\toptional\n",
        "veingine-schema\t1\ncomponent\tx\tX\tsparse\toptional\nfield\ty\tY\tu32\t-1\nend\n",
        "veingine-schema\t1\ncomponent\tx\tX\tsparse\toptional\nfield\ty\tY\ttext:99999999999\tx\nend\n",
        "veingine-"
        "schema\t1\ncomponent\tx\tX\tsparse\toptional\nfield\ty\tY\tu32\t1\nfield\ty\tOther\tf32\t2\nend\n",
        "veingine-"
        "schema\t1\ncomponent\tx\tX\tsparse\toptional\nend\ncomponent\tx\tOther\tarchetype\trequired\nend\n",
        "veingine-schema\t1\ncomponent\tx\t\xed\xa0\x80\tsparse\toptional\nend",
        "veingine-schema\t1\ncomponent\tx\tX\tsparse\toptional\textra\nend"};
    for (const char *entry : bad) {
        write_file(path, entry, strlen(entry));
        check(!schema_file_load(path, error, sizeof(error)) && *error, "reject malformed file");
    }
    const char nul[] = "veingine-schema\t1\n\0ignored";
    write_file(path, nul, sizeof(nul) - 1);
    check(!schema_file_load(path, error, sizeof(error)), "embedded NUL rejected");
    check(!unlink(path) && !mkfifo(path, 0600), "create FIFO");
    check(!schema_file_load(path, error, sizeof(error)), "FIFO rejected without blocking");
    check(!unlink(path) && !rmdir(dir), "cleanup");
}
} // namespace
int main() {
    property_tests();
    native_alignment_tests();
    asset_reference_tests();
    file_tests();
    puts("Editor schema: validation, exact scalar roundtrip, transactional rejection and external defaults "
         "passed");
}
