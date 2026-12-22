#include "document.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace veingine::editor;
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
static void put_u64(unsigned char *dst, uint64_t value) {
    for (unsigned i = 0; i < 8; ++i)
        dst[i] = static_cast<unsigned char>(value >> (i * 8));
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
    auto a = add(d, make("Root", "assets/a.mesh", 0, 2));
    auto b = add(d, make("Child", "assets/b.mesh", a, 3));
    auto removed = add(d, make("Removed"));
    check(document_remove(d, removed), "removed ID persisted high water");
    const auto rev = document_revision(d);
    // Runtime-only scene object must not be persisted or counted as authored.
    ecs::EcsEntity runtime{};
    const auto &ids = document_scene(d);
    const auto identity = scene::Transform{};
    check(ecs::ecs_spawn(document_world(d), {&ids.local, 1}, &runtime) == ecs::ECS_OK &&
              ecs::ecs_set(document_world(d), runtime, ids.local, &identity) == ecs::ECS_OK &&
              ecs::ecs_stats(document_world(d)).entities == 3 && document_count(d) == 2,
          "runtime-only entity not authored");
    check(document_save(d, good) && document_revision(d) == rev && !document_save(d, blocked),
          "atomic save and destination failure");
    struct stat status{};
    check(stat(blocked, &status) == 0 && S_ISDIR(status.st_mode), "failed save left destination intact");
    check(!document_save(d, fifo) && lstat(fifo, &status) == 0 && S_ISFIFO(status.st_mode) &&
              !document_save(d, symlink_path) && lstat(symlink_path, &status) == 0 && S_ISLNK(status.st_mode),
          "save refuses to overwrite special files");
    unsigned char original[4096]{}, mutated[4096]{};
    const auto n = read_file(good, original, sizeof(original));
    auto *world = document_world(d);
    const auto reject = [&]() {
        check(!document_load(d, bad) && document_world(d) == world && document_revision(d) == rev &&
                  document_count(d) == 2 && !strcmp(get(d, a).name, "Root") && get(d, b).parent == a &&
                  global_x(d, b) == 5,
              "malformed load is transactional");
    };
    write_file(bad, original, n - 1);
    reject();
    write_file(bad, original, n + 1);
    reject();
    // Binary protocol fixture offsets: 8 byte magic, 4 version, 4 count, 8 next ID;
    // each record begins with little-endian id then parent, then name length and bytes.
    memcpy(mutated, original, n);
    mutated[8] = 99;
    write_file(bad, mutated, n);
    reject();
    memcpy(mutated, original, n);
    put_u64(mutated + 32, b); // root now parents to its child => cycle
    write_file(bad, mutated, n);
    reject();
    memcpy(mutated, original, n);
    put_u64(mutated + 32, removed); // missing parent
    write_file(bad, mutated, n);
    reject();
    memcpy(mutated, original, n);
    mutated[44] = 0; // embedded NUL in serialized name field
    write_file(bad, mutated, n);
    reject();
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
    check(document_load(d, good) && document_world(d) != world && document_revision(d) == before_load + 1 &&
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
    document_destroy(d);
    unlink(good);
    unlink(bad);
    unlink(fifo);
    unlink(symlink_path);
    rmdir(blocked);
    rmdir(dir);
}
int main() {
    editing();
    validation_and_ring();
    persistence();
    puts(
        "Editor document: stable ECS ids, hierarchy, history, atomic persistence and malformed input passed");
}
