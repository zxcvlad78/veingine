#include "../src/internal.hpp"
#include "veingine/assets/catalog.hpp"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace veingine::assets;

#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                          \
            abort();                                                                                         \
        }                                                                                                    \
    } while (false)

static void file_at(int directory, const char *path) {
    int fd = openat(directory, path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    CHECK(fd >= 0);
    CHECK(close(fd) == 0);
}

static void larger_order() {
    constexpr uint32_t count = 1024;
    char root[] = "/tmp/veingine-asset-catalog-order-XXXXXX";
    CHECK(mkdtemp(root));
    const int fd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    CHECK(fd >= 0);
    char path[32]{};
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t key = (i * 37 + 19) % count;
        CHECK(snprintf(path, sizeof(path), "asset-%04u", key) == 10);
        file_at(fd, path);
    }
    auto *catalog = asset_catalog_create(root, count, 0, sizeof(path), nullptr, 0);
    CHECK(catalog && asset_catalog_count(catalog) == count);
    const auto *paths = asset_catalog_paths(catalog);
    CHECK(paths);
    for (uint32_t i = 0; i < count; ++i) {
        CHECK(snprintf(path, sizeof(path), "asset-%04u", i) == 10);
        CHECK(!strcmp(paths[i], path));
        CHECK(unlinkat(fd, path, 0) == 0);
    }
    asset_catalog_destroy(catalog);
    CHECK(close(fd) == 0 && rmdir(root) == 0);
}

int main() {
    larger_order();
    char root[] = "/tmp/veingine-asset-catalog-XXXXXX";
    CHECK(mkdtemp(root));
    int fd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    CHECK(fd >= 0);
    CHECK(mkdirat(fd, "z", 0700) == 0);
    CHECK(mkdirat(fd, "z/deep", 0700) == 0);
    CHECK(mkdirat(fd, "empty", 0700) == 0);
    file_at(fd, "z/deep/item");
    file_at(fd, "z/a");
    file_at(fd, "normal");
    file_at(fd, ".hidden");
    file_at(fd, "a.unknown");
    file_at(fd, "\xd1\x84\xd0\xb0\xd0\xb9\xd0\xbb"); // UTF-8 "файл"
    CHECK(symlinkat("normal", fd, "link-file") == 0);
    CHECK(symlinkat("z", fd, "link-dir") == 0);
    CHECK(symlinkat("..", fd, "z/escape") == 0);
    CHECK(symlinkat("/tmp", fd, "outside") == 0);
    CHECK(mkfifoat(fd, "pipe", 0600) == 0);
    CHECK(mkfifoat(fd, "z/deep/pipe", 0600) == 0);

    char error[128]{};
    auto *catalog = asset_catalog_create(root, 6, 2, 64, error, sizeof(error));
    CHECK(catalog && !*error && asset_catalog_count(catalog) == 6);
    const char *expected[]{".hidden", "a.unknown",   "normal",
                           "z/a",     "z/deep/item", "\xd1\x84\xd0\xb0\xd0\xb9\xd0\xbb"};
    const char *const *paths = asset_catalog_paths(catalog);
    CHECK(paths);
    for (uint32_t i = 0; i < 6; ++i)
        CHECK(!strcmp(paths[i], expected[i]));
    CHECK(paths == asset_catalog_paths(catalog));
    asset_catalog_destroy(catalog);

    CHECK(!asset_catalog_create(root, 5, 2, 64, error, sizeof(error)) && strstr(error, "count"));
    CHECK(!asset_catalog_create(root, 6, 1, 64, error, sizeof(error)) && strstr(error, "depth"));
    CHECK(!asset_catalog_create(root, 6, 2, 11, error, sizeof(error)) && strstr(error, "byte"));
    catalog = asset_catalog_create(root, 6, 2, 12, error, sizeof(error)); // 11-byte z/deep/item + NUL
    CHECK(catalog && asset_catalog_count(catalog) == 6 && !*error);
    asset_catalog_destroy(catalog);

    // Empty root has a valid zero-file catalog; max_depth=0 permits root files only.
    char empty_path[sizeof(root) + sizeof("/empty")];
    CHECK(snprintf(empty_path, sizeof(empty_path), "%s/empty", root) > 0);
    catalog = asset_catalog_create(empty_path, 1, 0, 2, error, sizeof(error));
    CHECK(catalog && asset_catalog_count(catalog) == 0);
    asset_catalog_destroy(catalog);
    CHECK(!asset_catalog_create(root, 6, 0, 64, error, sizeof(error)) && strstr(error, "depth"));

    // Invalid UTF-8 and noncanonical '' would otherwise create unreachable AssetServer keys.
    file_at(fd, "\xff");
    CHECK(!asset_catalog_create(root, 7, 2, 64, error, sizeof(error)) && strstr(error, "UTF-8"));
    CHECK(unlinkat(fd, "\xff", 0) == 0);
    file_at(fd, "bad\\name");
    CHECK(!asset_catalog_create(root, 7, 2, 64, error, sizeof(error)) && strstr(error, "UTF-8"));
    CHECK(unlinkat(fd, "bad\\name", 0) == 0);
    // Catalog path policy intentionally differs from schema text and pack controls.
    file_at(fd, "\xc2\x85");
    catalog = asset_catalog_create(root, 7, 2, 64, error, sizeof(error));
    CHECK(catalog && asset_catalog_count(catalog) == 7);
    asset_catalog_destroy(catalog);
    CHECK(unlinkat(fd, "\xc2\x85", 0) == 0);


    // A symlink supplied as root is refused even when the path ends in '/'.
    char link_path[sizeof(root) + sizeof("/link-dir/")];
    CHECK(snprintf(link_path, sizeof(link_path), "%s/link-dir/", root) > 0);
    CHECK(!asset_catalog_create(link_path, 6, 2, 64, error, sizeof(error)) && strstr(error, "root"));
    CHECK(!asset_catalog_create(root, 0, 2, 64, error, sizeof(error)) && strstr(error, "limits"));
    CHECK(!asset_catalog_create(root, 6, 2, 1, error, sizeof(error)) && strstr(error, "limits"));

    // Reproduce the pinned-parent escape: openat/fstatat through the child fd
    // remains valid after moving it OUTSIDE root. Root-confined resolution
    // must reject that path rather than publish the detached directory's names.
    char other[] = "/tmp/veingine-catalog-outside-XXXXXX";
    CHECK(mkdtemp(other));
    const int outside = open(other, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    const int child = openat(fd, "z", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    CHECK(outside >= 0 && child >= 0 && renameat(fd, "z", outside, "moved") == 0);
    struct stat detached{};
    CHECK(fstatat(child, "a", &detached, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(detached.st_mode));
    CHECK(detail::open_confined_path(fd, "z/a", O_PATH | O_CLOEXEC) < 0);
    CHECK(renameat(outside, "moved", fd, "z") == 0 && close(child) == 0 && close(outside) == 0 &&
          rmdir(other) == 0);
    CHECK(unlinkat(fd, "z/deep/item", 0) == 0);
    CHECK(unlinkat(fd, "z/deep/pipe", 0) == 0);
    CHECK(unlinkat(fd, "z/deep", AT_REMOVEDIR) == 0);
    CHECK(unlinkat(fd, "z/a", 0) == 0);
    CHECK(unlinkat(fd, "z/escape", 0) == 0);
    CHECK(unlinkat(fd, "z", AT_REMOVEDIR) == 0);
    CHECK(unlinkat(fd, "empty", AT_REMOVEDIR) == 0);
    CHECK(unlinkat(fd, "normal", 0) == 0);
    CHECK(unlinkat(fd, ".hidden", 0) == 0);
    CHECK(unlinkat(fd, "a.unknown", 0) == 0);
    CHECK(unlinkat(fd, "\xd1\x84\xd0\xb0\xd0\xb9\xd0\xbb", 0) == 0);
    CHECK(unlinkat(fd, "link-file", 0) == 0);
    CHECK(unlinkat(fd, "link-dir", 0) == 0);
    CHECK(unlinkat(fd, "outside", 0) == 0);
    CHECK(unlinkat(fd, "pipe", 0) == 0);
    CHECK(close(fd) == 0 && rmdir(root) == 0);
    CHECK(asset_catalog_count(nullptr) == 0 && !asset_catalog_paths(nullptr));
    asset_catalog_destroy(nullptr);
    puts("Asset catalog: recursive UTF-8 sort, limits, symlink/FIFO exclusion and cleanup passed");
}
