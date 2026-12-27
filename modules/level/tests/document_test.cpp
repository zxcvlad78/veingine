#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/level/document.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace veingine::level;
namespace ecs = veingine::ecs;
namespace scene = veingine::scene;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "document: %s\n", label);
        exit(1);
    }
}
static Object make(const char *name, const char *mesh = "", ObjectId parent = 0, float x = 0) {
    Object o{};
    check(strlen(name) < sizeof(o.name) && strlen(mesh) < sizeof(o.mesh), "test fixture length");
    memcpy(o.name, name, strlen(name));
    memcpy(o.mesh, mesh, strlen(mesh));
    o.parent = parent;
    o.transform.translation.x = x;
    return o;
}
static Object get(Document *d, ObjectId id) {
    Object o{};
    check(document_get(d, id, &o), "get object");
    return o;
}
static ObjectId add(Document *d, const Object &o) {
    ObjectId id{};
    check(document_add(d, o, &id) && id, "add object");
    return id;
}
static float global_x(Document *d, ObjectId id) {
    ecs::EcsEntity e{};
    check(document_entity(d, id, &e), "entity resolve");
    const auto *g = static_cast<const scene::GlobalTransform *>(
        ecs::ecs_get_const(document_world(d), e, document_scene(d).global));
    check(g, "global transform component present");
    return g->matrix.values[12];
}
static void editing() {
    auto *d = document_create(4, 16);
    check(d && document_count(d) == 0, "create");
    auto root = add(d, make("Root", "meshes/box.mesh", 0, 3));
    auto child = add(d, make("Child", "", root, 2));
    check(root != child && document_count(d) == 2 && global_x(d, child) == 5,
          "stable IDs and inherited transform");
    auto o = get(d, root);
    auto revision = document_revision(d);
    o.parent = child;
    check(!document_edit(d, o) && !document_remove(d, root) && document_revision(d) == revision &&
              get(d, root).parent == 0 && global_x(d, child) == 5,
          "cycle and non-leaf delete atomic");
    o = get(d, root);
    o.parent = child;
    o.mesh[0] = 0;
    check(!document_edit(d, o) && !strcmp(get(d, root).mesh, "meshes/box.mesh") &&
              document_component_present(d, root, 3) && document_revision(d) == revision &&
              global_x(d, child) == 5,
          "failed hierarchy edit restores optional mesh membership");
    o = get(d, root);
    o.mesh[0] = 0;
    o.transform.translation.x = 11;
    check(ecs::ecs_lock_structure(document_world(d)), "lock structure");
    check(!document_edit(d, o) && !strcmp(get(d, root).mesh, "meshes/box.mesh") && global_x(d, child) == 5 &&
              document_revision(d) == revision,
          "locked mesh removal rejects before editing authored fields");
    ecs::ecs_unlock_structure(document_world(d));
    o = get(d, root);
    o.transform.rotation = {};
    check(!document_edit(d, o) && document_revision(d) == revision, "zero quaternion rejected");
    o = get(d, root);
    o.transform.translation.x = FLT_MAX;
    o.transform.scale.x = FLT_MAX;
    check(!document_edit(d, o) && global_x(d, child) == 5 && document_revision(d) == revision,
          "overflowing descendant rejects whole edit");
    o = get(d, root);
    o.transform.translation.x = 8;
    strcpy(o.name, "Edited");
    check(document_edit(d, o) && global_x(d, child) == 10 && document_revision(d) == revision + 1,
          "successful edit updates authoritative transforms");
    check(document_edit(d, o) && document_revision(d) == revision + 1, "no-op leaves revision");
    check(document_undo(d) && !strcmp(get(d, root).name, "Root") && global_x(d, child) == 5 &&
              document_redo(d) && !strcmp(get(d, root).name, "Edited") && global_x(d, child) == 10,
          "undo/redo edit and descendants");
    auto c = get(d, child);
    c.parent = 0;
    check(document_edit(d, c) && global_x(d, child) == 2 && document_remove(d, root) &&
              document_count(d) == 1,
          "reparent and delete leaf");
    check(document_undo(d) && get(d, root).id == root && document_undo(d) && get(d, child).parent == root &&
              global_x(d, child) == 10,
          "undo removal/reparent preserves stable ID");
    c = get(d, child);
    strcpy(c.name, "Branch");
    check(document_edit(d, c) && !document_redo(d), "new edit discards redo branch");
    auto third = add(d, make("Third"));
    check(third > child && document_undo(d) && !document_get(d, third, &o), "undo add");
    auto fourth = add(d, make("Fourth"));
    check(fourth > third && !document_redo(d), "abandoned ID never reused");
    o = make("Fourth capacity");
    add(d, o);
    ObjectId out = 42;
    check(!document_add(d, o, &out) && out == 42 && document_count(d) == 4,
          "bounded document and unchanged out");
    document_destroy(d);
}
static void validation_and_ring() {
    auto *d = document_create(2, 2);
    check(d, "ring create");
    const char *bad_paths[]{"/abs", "../parent", "mesh/../x", "./mesh", "mesh//x", "mesh/", "C:x", "a\\b"};
    const auto old_rev = document_revision(d);
    ObjectId id = 19;
    for (const char *path : bad_paths)
        check(!document_add(d, make("Invalid path", path), &id) && id == 19 &&
                  document_revision(d) == old_rev,
              "unsafe mesh path rejected");
    auto invalid = make("Name");
    memset(invalid.name, 'x', sizeof(invalid.name));
    check(!document_add(d, invalid, &id), "unterminated name rejected");
    invalid = make("Name");
    invalid.name[0] = char(0xc0);
    invalid.name[1] = char(0x80);
    check(!document_add(d, invalid, &id), "overlong UTF-8 rejected");
    check(!document_add(d, make("", ""), &id) && !document_add(d, make("Missing parent", "", 42), &id),
          "empty name and absent parent rejected");
    auto first = add(d, make("\xd0\xa1\xd1\x86\xd0\xb5\xd0\xbd\xd0\xb0"));
    for (unsigned i = 0; i < 3; ++i) {
        auto o = get(d, first);
        o.transform.translation.x = static_cast<float>(i + 1);
        check(document_edit(d, o), "history edit");
    }
    check(document_undo(d) && global_x(d, first) == 2 && document_undo(d) && global_x(d, first) == 1 &&
              !document_undo(d) && document_redo(d) && global_x(d, first) == 2 && document_redo(d) &&
              global_x(d, first) == 3 && !document_redo(d),
          "bounded history ring");
    document_destroy(d);
    d = document_create(1, 0);
    check(d && add(d, make("No history")) && !document_undo(d) && !document_redo(d), "zero history capacity");
    document_destroy(d);
}
static size_t read_file(const char *path, unsigned char *data, size_t capacity) {
    FILE *f = fopen(path, "rb");
    check(f, "open saved file");
    size_t n = fread(data, 1, capacity, f);
    check(n < capacity && !ferror(f) && fclose(f) == 0, "read complete fixture");
    return n;
}
static void write_file(const char *path, const unsigned char *data, size_t n) {
    FILE *f = fopen(path, "wb");
    check(f && fwrite(data, 1, n, f) == n && fclose(f) == 0, "write malformed fixture");
}
static unsigned char *find_bytes(unsigned char *data, size_t n, const void *needle, size_t len) {
    for (size_t i = 0; len <= n && i <= n - len; ++i)
        if (!memcmp(data + i, needle, len))
            return data + i;
    return nullptr;
}
static void put_u32(unsigned char *&dst, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i)
        *dst++ = static_cast<unsigned char>(v >> (i * 8));
}
static void put_u64(unsigned char *&dst, uint64_t value) {
    put_u32(dst, static_cast<uint32_t>(value));
    put_u32(dst, static_cast<uint32_t>(value >> 32));
}
static void put_string(unsigned char *&dst, const char *s) {
    const auto n = strlen(s);
    put_u32(dst, static_cast<uint32_t>(n));
    memcpy(dst, s, n);
    dst += n;
}
static void legacy_record(unsigned char *&out, ObjectId id, ObjectId parent_id, const char *name,
                          const char *mesh, float x) {
    put_u64(out, id);
    put_u64(out, parent_id);
    put_string(out, name);
    put_string(out, mesh);
    const float fields[]{x, 0, 0, 0, 0, 0, 1, 1, 1, 1};
    for (float v : fields) {
        uint32_t bits{};
        memcpy(&bits, &v, sizeof(bits));
        put_u32(out, bits);
    }
}
static void persistence() {
    char dir[] = "/tmp/veingine-document-test.XXXXXX";
    check(mkdtemp(dir), "temporary directory");
    char good[256], bad[256], blocked[256], fifo[256], symlink_path[256];
    snprintf(good, sizeof(good), "%s/scene.vein", dir);
    snprintf(bad, sizeof(bad), "%s/bad.vein", dir);
    snprintf(blocked, sizeof(blocked), "%s/directory", dir);
    snprintf(fifo, sizeof(fifo), "%s/fifo.vein", dir);
    snprintf(symlink_path, sizeof(symlink_path), "%s/link.vein", dir);
    check(mkdir(blocked, 0700) == 0, "blocked destination");
    check(mkfifo(fifo, 0600) == 0 && symlink("scene.vein", symlink_path) == 0,
          "special destination fixtures");
    auto *d = document_create(8, 8, 2, 3, 4);
    check(d, "create runtime reserves");
    const auto *mesh_schema=document_schema(d,3);
    check(mesh_schema&&mesh_schema->properties[0].asset_kind&&
          !strcmp(mesh_schema->properties[0].asset_kind,"mesh")&&
          veingine::schema::schema_wire_signature(*mesh_schema)==UINT64_C(0x720e4a9bc1ca2e9a),
          "native mesh typed reference preserves original V3 signature");
    const auto world_token=document_world_generation(d);
    auto *other=document_create(1,0);
    check(other&&world_token&&document_world_generation(other)!=world_token&&!document_world_generation(nullptr),"unique nonzero live world tokens");
    document_destroy(other);
    auto a = add(d, make("Root", "assets/a.mesh", 0, 2));
    auto b = add(d, make("Child", "assets/b.mesh", a, 3));
    auto removed = add(d, make("Removed"));
    check(document_remove(d, removed), "removed ID persisted high water");
    const auto rev = document_revision(d);
    check(document_world_generation(d)==world_token,"ordinary edits preserve world token");
    // Runtime-only scene object must not be persisted or counted as authored.
    ecs::EcsEntity runtime{};
    const auto &ids = document_scene(d);
    const auto identity = scene::Transform{};
    check(ecs::ecs_spawn(document_world(d), {&ids.local, 1}, &runtime) == ecs::ECS_OK &&
              ecs::ecs_set(document_world(d), runtime, ids.local, &identity) == ecs::ECS_OK &&
              ecs::ecs_stats(document_world(d)).entities == 3 && document_count(d) == 2,
          "runtime-only entity not authored");
    check(document_save_new(d, good) && document_revision(d) == rev && !document_save(d, blocked),
          "atomic save and destination failure");
    struct stat status{};
    check(stat(blocked, &status) == 0 && S_ISDIR(status.st_mode), "failed save left destination intact");
    check(!document_save(d, fifo) && lstat(fifo, &status) == 0 && S_ISFIFO(status.st_mode) &&
              !document_save(d, symlink_path) && lstat(symlink_path, &status) == 0 && S_ISLNK(status.st_mode),
          "save refuses to overwrite special files");
    check(!document_load(d, fifo) && document_revision(d) == rev && document_count(d) == 2,
          "load rejects FIFO without changing current document");
    unsigned char original[4096]{}, mutated[4096]{};
    const auto n = read_file(good, original, sizeof(original));
    // Save As create-only path never replaces an existing regular file, even
    // when the in-memory document has now changed.
    constexpr unsigned char sentinel[]{0x42,0x33,0x99};
    write_file(bad,sentinel,sizeof(sentinel));
    check(!document_save_new(d,bad)&&read_file(bad,mutated,sizeof(mutated))==sizeof(sentinel)&&
          !memcmp(mutated,sentinel,sizeof(sentinel)),"create-only save preserves existing bytes");
    check(!document_save_new(d,good)&&read_file(good,mutated,sizeof(mutated))==n&&
          !memcmp(mutated,original,n),"create-only save refuses existing scene");

    auto *world = document_world(d);
    const auto reject = [&]() {
        check(!document_load(d, bad) && document_world(d) == world && document_revision(d) == rev &&
                  document_world_generation(d)==world_token &&
                  document_count(d) == 2 && !strcmp(get(d, a).name, "Root") && get(d, b).parent == a &&
                  global_x(d, b) == 5,
              "malformed load is transactional");
    };
    write_file(bad, original, n - 1);
    reject();
    write_file(bad, original, n + 1);
    reject();
    // V3 stable-key/signature/binary record corruption; no native memory layout.
    memcpy(mutated, original, n);
    mutated[8] = 99;
    write_file(bad, mutated, n);
    reject();
    const unsigned char root_parent[]{6,0,0,0,'p','a','r','e','n','t'};
    memcpy(mutated,original,n);
    auto *field=find_bytes(mutated,n,root_parent,sizeof(root_parent));
    check(field&&b<256&&removed<256,"root parent schema fixture");
    constexpr size_t parent_payload=sizeof(root_parent)+8+4;
    check(size_t(field-mutated)+parent_payload+8<=n,"parent bounds");
    field[parent_payload]=static_cast<unsigned char>(b);
    write_file(bad,mutated,n);reject();
    memcpy(mutated,original,n);field=find_bytes(mutated,n,root_parent,sizeof(root_parent));
    field[parent_payload]=static_cast<unsigned char>(removed);
    write_file(bad,mutated,n);reject();
    memcpy(mutated,original,n);field=find_bytes(mutated,n,"Root",4);
    check(field,"root text fixture");field[0]=0;
    write_file(bad,mutated,n);reject();
    memcpy(mutated,original,n);field=find_bytes(mutated,n,root_parent,sizeof(root_parent));
    field[sizeof(root_parent)]^=1; // incompatible reflected schema signature
    write_file(bad,mutated,n);reject();
    Object restored{};
    check(document_undo(d) && document_get(d, removed, &restored) && document_redo(d) &&
              !document_get(d, removed, &restored),
          "undo history retained after invalid load");
    // Reparent an earlier object beneath a later object to exercise forward references.
    auto oa = get(d, a), ob = get(d, b);
    ob.parent = 0;
    oa.parent = b;
    check(document_edit(d, ob) && document_edit(d, oa) && document_save(d, good), "save forward parent");
    const uint64_t before_load = document_revision(d);
    world = document_world(d);
    check(document_load(d, symlink_path) && document_world(d) != world && document_revision(d) == before_load + 1 &&
              document_world_generation(d)!=world_token && document_world_generation(d)!=0 &&
              document_count(d) == 2 && ecs::ecs_stats(document_world(d)).entities == 2 &&
              get(d, a).parent == b && global_x(d, a) == 5 && !document_undo(d) && !document_redo(d),
          "round trip hierarchy, fresh world and reset history");
    const auto &loaded_ids = document_scene(d);
    ecs::EcsEntity aux{};
    check(ecs::ecs_spawn(document_world(d), {&loaded_ids.local, 1}, &aux) == ecs::ECS_OK,
          "runtime reserves survive load");
    check(ecs::ecs_set(document_world(d), aux, loaded_ids.local, &identity) == ecs::ECS_OK,
          "initialize runtime object");
    const auto new_id = add(d, make("New"));
    check(new_id > removed && document_object_at(d, 0, &restored) && restored.id == a &&
              document_object_at(d, 2, &restored) && restored.id == new_id,
          "high water survives load and index stays sorted");
    unsigned char legacy[1024]{'V', 'E', 'I', 'N', 'D', 'O', 'C', 0};
    unsigned char *cursor = legacy + 8;
    put_u32(cursor, 1);
    put_u32(cursor, 2);
    put_u64(cursor, 9);
    legacy_record(cursor, 2, 4, "Legacy child", "", 2);
    legacy_record(cursor, 4, 0, "Legacy root", "assets/a.mesh", 5);
    write_file(good, legacy, size_t(cursor - legacy));
    check(document_load(d, good) && document_count(d) == 2 && global_x(d, 2) == 7 && get(d, 2).parent == 4 &&
              !document_component_present(d, 2, 3) && document_component_present(d, 4, 3) &&
              add(d, make("After legacy")) == 9,
          "V1 backwards-compatible hierarchy, optional mesh and high water");
    // Previous V2 stable-name/text format remains readable, but new saves use
    // exactly the same binary schema codec as Lua ECSDB and net.
    unsigned char old_v2[1024]{'V','E','I','N','D','O','C',0};
    cursor=old_v2+8;put_u32(cursor,2);put_u32(cursor,1);put_u64(cursor,10);
    put_u64(cursor,9);put_u32(cursor,3);
    auto old_field=[&](const char *key,veingine::schema::PropertyType type,const char *value){
        put_string(cursor,key);put_u32(cursor,uint32_t(type));put_string(cursor,value);
    };
    put_string(cursor,"name");put_u32(cursor,1);old_field("name",veingine::schema::PropertyType::text,"V2 object");
    put_string(cursor,"parent");put_u32(cursor,1);old_field("id",veingine::schema::PropertyType::u64,"0");
    put_string(cursor,"transform");put_u32(cursor,10);
    const char *keys[]{"position.x","position.y","position.z","rotation.x","rotation.y","rotation.z","rotation.w","scale.x","scale.y","scale.z"};
    for(uint32_t i=0;i<10;++i)old_field(keys[i],veingine::schema::PropertyType::f32,i==0?"6":i>=6?"1":"0");
    write_file(good,old_v2,size_t(cursor-old_v2));
    check(document_load(d,good)&&document_count(d)==1&&!strcmp(get(d,9).name,"V2 object")&&global_x(d,9)==6,"V2 migration through shared schema validation");
    check(document_save(d,good)&&read_file(good,original,sizeof(original))>8&&original[8]==3,"legacy save upgraded to V3");
    document_destroy(d);
    unlink(good);
    unlink(bad);
    unlink(fifo);
    unlink(symlink_path);
    rmdir(blocked);
    rmdir(dir);
}
struct alignas(128) Custom {
    float mass;
    uint32_t count;
    char label[32];
};
static constexpr Custom defaults{2.5f, 4, "Original"};
static bool validate_custom(const void *p){return p&&uintptr_t(p)%alignof(Custom)==0&&static_cast<const Custom *>(p)->mass>=0;}
static constexpr veingine::schema::Property properties[]{
    {"mass", "Mass", veingine::schema::PropertyType::f32, offsetof(Custom, mass), 0},
    {"count", "Count", veingine::schema::PropertyType::u32, offsetof(Custom, count), 0},
    {"label", "Label", veingine::schema::PropertyType::text, offsetof(Custom, label), sizeof(Custom::label)},
};
static constexpr uint32_t required_default = 7;
static constexpr veingine::schema::Property required_fields[]{
    {"value", "Value", veingine::schema::PropertyType::u32, 0, 0}};
static constexpr veingine::schema::Schema custom_schemas[]{
    {"sample", "Sample", properties, &defaults, {sizeof(Custom), alignof(Custom), ecs::ECS_SPARSE}, 3, false,validate_custom},
    {"marker", "Marker", nullptr, nullptr, {0, 1, ecs::ECS_ARCHETYPE}, 0, false},
    {"required",
     "Required",
     required_fields,
     &required_default,
     {sizeof(uint32_t), alignof(uint32_t), ecs::ECS_ARCHETYPE},
     1,
     true},
};
static bool property_equals(Document *d, ObjectId id, uint32_t schema, uint32_t property, const char *value) {
    char text[128]{};
    return document_property_text(d, id, schema, property, text, sizeof(text)) && !strcmp(text, value);
}
static void generic_components() {
    constexpr uint32_t sample = 4, marker = 5, required = 6, mesh = 3;
    check(document_authored_archetype_capacity(8, custom_schemas, 3) == 4 &&
              document_authored_archetype_capacity(1, nullptr, 0) == 1 &&
              !document_authored_archetype_capacity(8, nullptr, 3),
          "runtime reserve uses exact authored signature budget");
    Custom invalid_default{};
    invalid_default.mass = INFINITY;
    auto invalid_schema = custom_schemas[0];
    invalid_schema.initial = &invalid_default;
    check(!document_create(8, 24, 0, 0, 0, &invalid_schema, 1),
          "document rejects invalid native schema default");
    auto *d = document_create(8, 24, 2, 3, 4, custom_schemas, 3);
    check(d && document_schema_count(d) == 7 && document_schema(d, sample) == &custom_schemas[0] &&
              document_schema(d, 0)->required && !document_schema(d, mesh)->required &&
              !document_schema(d, 7),
          "generic schema registry");
    auto a = add(d, make("A")), b = add(d, make("B"));
    check(property_equals(d, a, required, 0, "7") && !document_component_remove(d, a, required) &&
              document_component_add(d, a, sample) && document_component_add(d, b, sample) &&
              document_component_add(d, a, marker) && !document_component_present(d, b, marker) &&
              document_component_add(d, a, mesh),
          "independent authoring and tag");
    check(property_equals(d, a, sample, 0, "2.5") && property_equals(d, a, mesh, 0, "") &&
              document_property_set(d, a, sample, 0, "4.5") &&
              document_property_set(d, a, sample, 1, "123") &&
              document_property_set(d, a, sample, 2, "Custom") &&
              document_property_set(d, a, required, 0, "99") && property_equals(d, b, sample, 0, "2.5"),
          "generic mutations and defaults");
    ecs::EcsComponent component{}, invalid = 123;
    ecs::EcsEntity entity{};
    check(document_component_id(d, sample, &component) && document_entity(d, a, &entity) &&
              !document_component_id(d, 99, &invalid) && invalid == 123,
          "current ECS component ID and invalid output unchanged");
    const auto *actual =
        static_cast<const Custom *>(ecs::ecs_get_const(document_world(d), entity, component));
    check(actual && actual->mass == 4.5f && actual->count == 123 && !strcmp(actual->label, "Custom"),
          "generic edited custom storage is real ECS data");
    auto rev = document_revision(d);
    check(!document_property_set(d,a,sample,0,"-1") && !document_property_set(d, a, sample, 1, "-1") && !document_property_set(d, a, mesh, 0, "../x") &&
              !document_property_set(d, a, 1, 0, "999") && document_revision(d) == rev && document_undo(d) &&
              property_equals(d, a, required, 0, "7") && document_redo(d) &&
              property_equals(d, a, required, 0, "99"),
          "validation and property history");
    ObjectId copy{};
    check(document_duplicate(d, a, &copy) && copy != a && copy != b &&
              property_equals(d, copy, sample, 2, "Custom") && property_equals(d, copy, required, 0, "99") &&
              document_component_present(d, copy, marker) && document_component_present(d, copy, mesh) &&
              property_equals(d, copy, mesh, 0, ""),
          "duplicate arbitrary data/tag/empty mesh");
    check(document_undo(d) && !document_component_present(d, copy, sample) && document_redo(d) &&
              property_equals(d, copy, sample, 1, "123"),
          "duplicate history");
    check(document_component_remove(d, copy, sample) && !document_component_present(d, copy, sample) &&
              document_undo(d) && property_equals(d, copy, sample, 0, "4.5") && document_remove(d, copy) &&
              !document_component_present(d, copy, marker) && document_undo(d) &&
              document_component_present(d, copy, marker) && property_equals(d, copy, sample, 1, "123"),
          "component and entity deletion undo");
    check(document_property_set(d, a, 0, 0, "Renamed") && document_property_set(d, a, 2, 0, "3") &&
              !strcmp(get(d, a).name, "Renamed") && global_x(d, a) == 3,
          "builtin scalar adapters");
    char dir[] = "/tmp/veingine-generic-test.XXXXXX";
    check(mkdtemp(dir), "generic temp directory");
    char good[256], bad[256];
    snprintf(good, sizeof(good), "%s/scene.vein", dir);
    snprintf(bad, sizeof(bad), "%s/bad.vein", dir);
    check(document_save(d, good), "save generic");
    unsigned char bytes[8192]{};
    const size_t n = read_file(good, bytes, sizeof(bytes));
    auto *world = document_world(d);
    rev = document_revision(d);
    auto *key = find_bytes(bytes, n, "sample", 6);
    check(key, "serialized custom stable key");
    key[0] = 'x';
    write_file(bad, bytes, n);
    check(!document_load(d, bad) && document_world(d) == world && document_revision(d) == rev &&
              property_equals(d, a, sample, 2, "Custom"),
          "unknown schema transactional rejection");
    auto *omitted = document_create(8, 4);
    check(omitted && !document_load(omitted, good), "missing schema rejects rather than loses data");
    document_destroy(omitted);
    // Reordered schema descriptors are resolved by names, never registry IDs.
    const veingine::schema::Schema reordered[]{custom_schemas[2], custom_schemas[1], custom_schemas[0]};
    auto *loaded = document_create(8, 4, 0, 0, 0, reordered, 3);
    check(loaded && document_load(loaded, good) && property_equals(loaded, a, 6, 2, "Custom") &&
              property_equals(loaded, b, 6, 0, "2.5") && property_equals(loaded, copy, 4, 0, "99") &&
              document_component_present(loaded, copy, marker) &&
              document_component_present(loaded, copy, mesh) && property_equals(loaded, copy, mesh, 0, "") &&
              !document_undo(loaded),
          "typed schema roundtrip by key, independent values and empty mesh");
    check(document_component_id(loaded, 6, &component) && document_entity(loaded, copy, &entity),
          "reacquire component and entity IDs after reordered schema load");
    actual = static_cast<const Custom *>(ecs::ecs_get_const(document_world(loaded), entity, component));
    check(actual && actual->mass == 4.5f && actual->count == 123 && !strcmp(actual->label, "Custom"),
          "loaded typed component bytes match properties");
    document_destroy(loaded);
    document_destroy(d);
    unlink(good);
    unlink(bad);
    rmdir(dir);
}
static void many_schema_codec(){
    // Mixed-size values, zero-sized tags, absent entries and a reversed
    // receiving registry exercise cached offset/key lookup and compaction.
    constexpr uint32_t count=48,objects=5;
    char keys[count][24]{};
    uint32_t defaults[count]{};
    veingine::schema::Schema authored[count]{},reordered[count]{};
    for(uint32_t i=0;i<count;++i){
        snprintf(keys[i],sizeof(keys[i]),"schema_%02u",(i*17)%count);
        defaults[i]=i+100;
        const bool tag=i%3==0;
        authored[i]={keys[i],"Schema fixture",tag?nullptr:required_fields,tag?nullptr:&defaults[i],
                     {tag?0:sizeof(uint32_t),tag?1:alignof(uint32_t),ecs::ECS_SPARSE},tag?0u:1u,false};
        reordered[count-1-i]=authored[i];
    }
    auto *source=document_create(objects,0,0,0,0,authored,count);
    auto *target=document_create(objects,0,0,0,0,reordered,count);
    check(source&&target,"wide schema codec fixtures");
    ObjectId ids[objects]{};
    for(uint32_t o=0;o<objects;++o){
        ids[o]=add(source,make("Wide object"));
        for(uint32_t i=0;i<count;++i)
            if((o+i)%4!=0)check(document_component_add(source,ids[o],4+i),"wide composition");
    }
    char path[]="/tmp/veingine-wide-schema-XXXXXX";
    const int fd=mkstemp(path);
    check(fd>=0&&close(fd)==0,"wide codec fixture path");
    check(document_save(source,path)&&document_load(target,path),"wide registry reversed load");
    for(uint32_t o=0;o<objects;++o)for(uint32_t i=0;i<count;++i){
        const uint32_t schema=4+count-1-i;
        const bool expected=(o+i)%4!=0;
        check(document_component_present(target,ids[o],schema)==expected,"wide registry membership");
        if(expected&&i%3!=0){
            char value[24]{};
            snprintf(value,sizeof(value),"%u",defaults[i]);
            check(property_equals(target,ids[o],schema,0,value),"wide registry cached offset value");
        }
    }
    unlink(path);document_destroy(source);document_destroy(target);
}
static void bounded_reader(){
    // 260 custom schemas give the bounded reader its full 64-value budget.
    // The same file spans empty/required-only, exactly 64, and 65 actual
    // custom values and is received with reversed authored schema order.
    constexpr uint32_t count=260,objects=4;
    char keys[count][24]{};
    uint32_t defaults[count]{};
    veingine::schema::Schema authored[count]{},reordered[count]{};
    for(uint32_t i=0;i<count;++i){
        snprintf(keys[i],sizeof(keys[i]),"schema_%03u",count-1-i);
        defaults[i]=i+100;
        const bool tag=i%5==0&&i!=count-1;
        authored[i]={keys[i],"Schema fixture",tag?nullptr:required_fields,tag?nullptr:&defaults[i],
                     {tag?0:sizeof(uint32_t),tag?1:alignof(uint32_t),ecs::ECS_SPARSE},
                     tag?0u:1u,i==count-1};
        reordered[count-1-i]=authored[i];
    }
    auto *source=document_create(objects,0,0,0,0,authored,count);
    auto *target=document_create(objects,0,0,0,0,reordered,count);
    check(source&&target,"bounded reader fixtures");
    const auto first=add(source,make("Required only")),at64=add(source,make("At budget","assets/a.mesh")),
               at65=add(source,make("Above budget")),last=add(source,make("Sparse after wide"));
    for(uint32_t i=0;i<64;++i){
        if(i<63)check(document_component_add(source,at64,4+i),"64 actual components");
        check(document_component_add(source,at65,4+i),"65 actual components");
    }
    check(document_component_add(source,last,4+128)&&document_component_add(source,last,4+1),"last sparse record");
    check(document_property_set(source,last,4+1,0,"987"),"last sparse value");
    auto first_object=get(source,first);first_object.parent=last;
    check(document_edit(source,first_object),"forward parent");
    char dir[]="/tmp/veingine-bounded-reader-XXXXXX";
    check(mkdtemp(dir),"bounded reader directory");
    char good[128]{},bad[128]{};
    snprintf(good,sizeof(good),"%s/good.vein",dir);snprintf(bad,sizeof(bad),"%s/bad.vein",dir);
    check(document_save(source,good)&&document_load(target,good)&&document_count(target)==objects&&
          get(target,first).parent==last,"load across boundary with forward parent");
    const ObjectId ids[]{first,at64,at65,last};
    for(uint32_t o=0;o<objects;++o)for(uint32_t i=0;i<count;++i){
        const bool expected=i==count-1||(o==1&&i<63)||(o==2&&i<64)||(o==3&&(i==1||i==128));
        const uint32_t schema=4+count-1-i;
        check(document_component_present(target,ids[o],schema)==expected,"bounded reader exact membership/reset");
        if(expected&&!(i%5==0&&i!=count-1)){
            char value[24]{};
            snprintf(value,sizeof(value),"%u",o==3&&i==1?987:defaults[i]);
            check(property_equals(target,ids[o],schema,0,value),"bounded reader exact native data");
        }
    }
    unsigned char file[16384]{};
    const size_t n=read_file(good,file,sizeof(file));
    check(n>0&&n<sizeof(file),"bounded fixture size");
    write_file(bad,file,n-1);
    auto *world=document_world(target);const auto generation=document_world_generation(target),rev=document_revision(target);
    check(!document_load(target,bad)&&document_world(target)==world&&document_world_generation(target)==generation&&
          document_revision(target)==rev&&document_count(target)==objects&&get(target,first).parent==last,
          "partial sparse record leaves existing world intact");
    // Preserve V1 default admission and V2 required-component validation in
    // a large registry even when a record contains only a few components.
    unsigned char legacy[2048]{'V','E','I','N','D','O','C',0};
    unsigned char *cursor=legacy+8;put_u32(cursor,1);put_u32(cursor,1);put_u64(cursor,2);
    legacy_record(cursor,1,0,"Legacy","",0);
    write_file(bad,legacy,size_t(cursor-legacy));
    check(document_load(target,bad)&&document_count(target)==1&&document_component_present(target,1,4),
          "V1 required default preserved");
    cursor=legacy+8;put_u32(cursor,2);put_u32(cursor,1);put_u64(cursor,2);put_u64(cursor,1);
    unsigned char *record_count=cursor;put_u32(cursor,3);
    auto field=[&](const char *name,veingine::schema::PropertyType type,const char *value){
        put_string(cursor,name);put_u32(cursor,uint32_t(type));put_string(cursor,value);
    };
    put_string(cursor,"name");put_u32(cursor,1);field("name",veingine::schema::PropertyType::text,"V2");
    put_string(cursor,"parent");put_u32(cursor,1);field("id",veingine::schema::PropertyType::u64,"0");
    put_string(cursor,"transform");put_u32(cursor,10);
    const char *transform_keys[]{"position.x","position.y","position.z","rotation.x","rotation.y","rotation.z","rotation.w","scale.x","scale.y","scale.z"};
    for(uint32_t i=0;i<10;++i)field(transform_keys[i],veingine::schema::PropertyType::f32,i>=6?"1":"0");
    write_file(bad,legacy,size_t(cursor-legacy));
    world=document_world(target);
    check(!document_load(target,bad)&&document_world(target)==world&&get(target,1).name[0]=='L',
          "V2 missing required schema rejects staging");
    put_u32(record_count,4);
    put_string(cursor,keys[count-1]);put_u32(cursor,1);field(required_fields[0].key,veingine::schema::PropertyType::u32,"321");
    write_file(bad,legacy,size_t(cursor-legacy));
    check(document_load(target,bad)&&property_equals(target,1,4,0,"321"),"V2 sparse decode required value");
    unlink(good);unlink(bad);rmdir(dir);
    document_destroy(source);document_destroy(target);
}
static void compact_history() {
    // A project may have a wide optional component. Absent storage must not
    // be reserved in a history payload merely because the type is registered.
    constexpr size_t large_size = 1024 * 1024;
    constexpr veingine::schema::Schema schemas[]{
        {"large_optional", "Large optional", nullptr, nullptr, {large_size, 1, ecs::ECS_SPARSE}, 0, false},
        {"flag", "Flag", nullptr, nullptr, {0, 1, ecs::ECS_SPARSE}, 0, false},
        {"value",
         "Value",
         required_fields,
         &required_default,
         {sizeof(uint32_t), alignof(uint32_t), ecs::ECS_SPARSE},
         1,
         false},
    };
    constexpr uint32_t large = 4, flag = 5, value = 6;
    auto *d = document_create(5, 2, 0, 0, 0, schemas, 3);
    check(d, "compact history fixture");
    auto a = add(d, make("A"));
    ObjectId b{};
    check(document_duplicate(d, a, &b) && document_remove(d, b) && document_history_payload_bytes(d) == 0,
          "all absent components require no history payload allocation");
    check(document_component_add(d, a, flag) && document_duplicate(d, a, &b) &&
              document_history_payload_bytes(d) == 3 && !document_component_present(d, b, large) &&
              document_component_present(d, b, flag),
          "tag snapshot stores only schema presence markers");
    check(document_component_add(d, a, value) && document_duplicate(d, a, &b) &&
              document_history_payload_bytes(d) == sizeof(uint32_t) * 2 + 3 &&
              property_equals(d, b, value, 0, "7") && document_component_present(d, b, flag),
          "packed history stores present bytes, eviction releases earlier payload");
    check(document_undo(d) && document_history_payload_bytes(d) == sizeof(uint32_t) * 2 + 3 &&
              document_redo(d) && property_equals(d, b, value, 0, "7"),
          "packed undo/redo reconstructs membership and payload");
    check(document_undo(d) && document_component_remove(d, a, flag) && !document_redo(d) &&
              document_history_payload_bytes(d) == sizeof(uint32_t),
          "discarding redo branch releases packed snapshot");
    document_destroy(d);
}
static void savepoint_history() {
    auto *d = document_create(4, 2);
    check(d && document_content_state(d) && !document_content_state(nullptr), "content-state fixture");
    const auto empty = document_content_state(d);
    auto id = add(d, make("A"));
    const auto saved = document_content_state(d), rev = document_revision(d);
    check(saved != empty && document_undo(d) && document_content_state(d) == empty &&
          document_revision(d) == rev + 1 && document_redo(d) && document_content_state(d) == saved &&
          document_revision(d) == rev + 2, "undo/redo restores content state but advances mutation revision");
    auto o = get(d,id);strcpy(o.name,"B");
    check(document_edit(d,o),"edit after save");
    const auto abandoned = document_content_state(d);
    check(document_undo(d) && document_content_state(d) == saved && document_edit(d,o) &&
          document_content_state(d) != abandoned && !document_redo(d),"new branch never reuses saved token");
    const auto branch = document_content_state(d);const auto before = document_revision(d);
    check(document_edit(d,o) && document_revision(d)==before && document_content_state(d)==branch,
          "no-op preserves both tokens");
    o.parent=id;
    check(!document_edit(d,o) && document_revision(d)==before && document_content_state(d)==branch,
          "failed edit preserves tokens");
    o.parent=0;strcpy(o.name,"C");
    check(document_edit(d,o),"history ring first eviction");
    strcpy(o.name,"D");check(document_edit(d,o),"history ring second eviction");
    check(document_undo(d) && document_undo(d) && document_content_state(d)==branch && !document_undo(d),
          "oldest retained predecessor still restores its content token");
    char path[]="/tmp/veingine-savepoint-XXXXXX";int fd=mkstemp(path);
    check(fd>=0,"savepoint temp path");close(fd);
    check(document_save(d,path),"savepoint persisted");
    check(!document_load(d,"/dev/null") && document_content_state(d)==branch,"failed load preserves token");
    check(document_load(d,path) && document_content_state(d)!=branch && !document_undo(d),
          "successful load starts a fresh history state");
    unlink(path);document_destroy(d);
    d=document_create(2,0);check(d,"history disabled");const auto state=document_content_state(d);
    add(d,make("No history"));check(document_content_state(d)!=state&&!document_undo(d),
          "content token still advances without history");document_destroy(d);
}
int main() {
    savepoint_history();
    editing();
    validation_and_ring();
    persistence();
    generic_components();
    many_schema_codec();
    bounded_reader();
    compact_history();
    puts(
        "Editor document: stable ECS ids, hierarchy, history, atomic persistence and malformed input passed");
}
