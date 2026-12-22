#include "veingine/assets/catalog.hpp"
#include "internal.hpp"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace veingine::assets {

struct AssetCatalog {
    char **paths;
    uint32_t count;
};

namespace {
struct Directory {
    DIR *handle;
    size_t path_length;
};

void message(char *error, size_t capacity, const char *reason, int system_error = 0) {
    if (!error || !capacity)
        return;
    if (system_error)
        snprintf(error, capacity, "%s: %s", reason, strerror(system_error));
    else
        snprintf(error, capacity, "%s", reason);
}

bool valid_component(const char *name) {
    const auto *p = reinterpret_cast<const uint8_t *>(name);
    while (*p) {
        const uint8_t first = *p++;
        if (first < 0x80) {
            // AssetServer's canonical keys reject backslash.
            if (first == '\\' || first == '/')
                return false;
            continue;
        }
        unsigned remaining;
        uint32_t value, minimum;
        if (first >= 0xc2 && first <= 0xdf) {
            remaining = 1;
            value = first & 0x1f;
            minimum = 0x80;
        } else if (first >= 0xe0 && first <= 0xef) {
            remaining = 2;
            value = first & 0x0f;
            minimum = 0x800;
        } else if (first >= 0xf0 && first <= 0xf4) {
            remaining = 3;
            value = first & 0x07;
            minimum = 0x10000;
        } else
            return false;
        while (remaining--) {
            const uint8_t next = *p++;
            if ((next & 0xc0) != 0x80)
                return false;
            value = (value << 6) | (next & 0x3f);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
            return false;
    }
    return true;
}

void sift(char **paths, uint32_t root, uint32_t count) {
    while (root < count / 2) {
        uint32_t child = root * 2 + 1;
        if (child + 1 < count && strcmp(paths[child], paths[child + 1]) < 0)
            ++child;
        if (strcmp(paths[root], paths[child]) >= 0)
            break;
        char *tmp = paths[root];
        paths[root] = paths[child];
        paths[child] = tmp;
        root = child;
    }
}

void sort_paths(AssetCatalog *catalog) {
    for (uint32_t i = catalog->count / 2; i; --i)
        sift(catalog->paths, i - 1, catalog->count);
    for (uint32_t i = catalog->count; i > 1; --i) {
        char *tmp = catalog->paths[0];
        catalog->paths[0] = catalog->paths[i - 1];
        catalog->paths[i - 1] = tmp;
        sift(catalog->paths, 0, i - 1);
    }
}

int open_root(const char *root) {
    // O_NOFOLLOW applies to the actual last component, so strip trailing
    // slashes (except "/" itself). Intermediate root components are chosen
    // by the caller; all descendants are opened relative to pinned fds.
    const size_t length = strlen(root);
    size_t end = length;
    while (end > 1 && root[end - 1] == '/')
        --end;
    if (end == length)
        return open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    char *copy = static_cast<char *>(malloc(end + 1));
    if (!copy) {
        errno = ENOMEM;
        return -1;
    }
    memcpy(copy, root, end);
    copy[end] = 0;
    const int fd = open(copy, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    const int saved = errno;
    free(copy);
    errno = saved;
    return fd;
}

bool enumerate(AssetCatalog *catalog, DIR *root, Directory *stack, char *path, uint32_t max_files,
               uint32_t max_depth, size_t path_bytes, char *error, size_t capacity) {
    size_t depth = 0;
    stack[0] = {root, 0};
    const int root_fd = dirfd(root);
    if (root_fd < 0) {
        message(error, capacity, "asset root descriptor unavailable", errno);
        closedir(root);
        return false;
    }
    bool ok = false;
    for (;;) {
        auto &frame = stack[depth];
        path[frame.path_length] = 0;
        errno = 0;
        dirent *entry = readdir(frame.handle);
        if (!entry) {
            if (errno) {
                message(error, capacity, "asset directory read failed", errno);
                break;
            }
            closedir(frame.handle);
            frame.handle = nullptr;
            if (!depth) {
                ok = true;
                break;
            }
            --depth;
            continue;
        }

        const char *name = entry->d_name;
        if (!strcmp(name, ".") || !strcmp(name, ".."))
            continue;
        const int parent = dirfd(frame.handle);
        if (parent < 0) {
            message(error, capacity, "asset directory descriptor unavailable", errno);
            break;
        }
        struct stat expected{};
        if (fstatat(parent, name, &expected, AT_SYMLINK_NOFOLLOW) < 0) {
            message(error, capacity, "asset entry stat failed", errno);
            break;
        }
        const bool directory = S_ISDIR(expected.st_mode);
        if (!directory && !S_ISREG(expected.st_mode))
            continue;

        if (!valid_component(name)) {
            message(error, capacity, "asset path is not a canonical UTF-8 path");
            break;
        }
        const size_t length = strlen(name);
        const size_t separator = frame.path_length != 0;
        // path_length is always below path_bytes: reserve separator and NUL.
        const size_t available = path_bytes - frame.path_length - 1;
        if (separator > available || length > available - separator) {
            message(error, capacity, "asset path byte limit exceeded");
            break;
        }
        size_t end = frame.path_length;
        if (separator)
            path[end++] = '/';
        memcpy(path + end, name, length + 1);
        end += length;

        if (!directory && catalog->count == max_files) {
            message(error, capacity, "asset file count limit exceeded");
            break;
        }
        if (directory && depth == max_depth) {
            message(error, capacity, "asset directory depth limit exceeded");
            break;
        }
        // A pinned child directory may be moved outside the root after opening.
        // Resolve every candidate from the original root, not just its pinned
        // parent fd, and compare the inode before returning names or descending.
        const int flags = directory ? O_RDONLY | O_DIRECTORY | O_CLOEXEC : O_PATH | O_CLOEXEC;
        const int fd = detail::open_confined_path(root_fd, path, uint64_t(flags));
        if (fd < 0) {
            message(error, capacity, "asset entry changed or escaped during enumeration", errno);
            break;
        }
        struct stat actual{};
        const int rc = fstat(fd, &actual);
        if (rc < 0 || (directory ? !S_ISDIR(actual.st_mode) : !S_ISREG(actual.st_mode)) ||
            actual.st_dev != expected.st_dev || actual.st_ino != expected.st_ino) {
            const int saved = rc < 0 ? errno : EAGAIN;
            close(fd);
            message(error, capacity, "asset entry changed during enumeration", saved);
            break;
        }
        if (!directory) {
            close(fd);
            char *copy = static_cast<char *>(malloc(end + 1));
            if (!copy) {
                message(error, capacity, "asset path allocation failed", ENOMEM);
                break;
            }
            memcpy(copy, path, end + 1);
            catalog->paths[catalog->count++] = copy;
            continue;
        }
        DIR *child = fdopendir(fd);
        if (!child) {
            const int saved = errno;
            close(fd);
            message(error, capacity, "asset subdirectory stream failed", saved);
            break;
        }
        stack[++depth] = {child, end};
    }

    // On any failure, close all open pinned directories; caller discards every path.
    for (size_t i = 0; i <= depth; ++i)
        if (stack[i].handle)
            closedir(stack[i].handle);
    return ok;
}
} // namespace

AssetCatalog *asset_catalog_create(const char *root, uint32_t max_files, uint32_t max_depth,
                                   size_t max_path_bytes, char *error, size_t capacity) {
    message(error, capacity, "");
    if (!root || !*root || !max_files || max_path_bytes < 2 ||
        size_t(max_files) > SIZE_MAX / sizeof(char *) || size_t(max_files) > SIZE_MAX / max_path_bytes ||
        uint64_t(max_depth) + 1 > SIZE_MAX / sizeof(Directory)) {
        message(error, capacity, "invalid asset catalog limits");
        return nullptr;
    }
    auto *catalog = static_cast<AssetCatalog *>(calloc(1, sizeof(AssetCatalog)));
    if (!catalog) {
        message(error, capacity, "asset catalog allocation failed", ENOMEM);
        return nullptr;
    }
    catalog->paths = static_cast<char **>(malloc(size_t(max_files) * sizeof(char *)));
    auto *stack = static_cast<Directory *>(calloc(size_t(max_depth) + 1, sizeof(Directory)));
    auto *path = static_cast<char *>(malloc(max_path_bytes));
    if (!catalog->paths || !stack || !path) {
        message(error, capacity, "asset catalog allocation failed", ENOMEM);
        free(stack);
        free(path);
        asset_catalog_destroy(catalog);
        return nullptr;
    }

    const int fd = open_root(root);
    DIR *directory = fd >= 0 ? fdopendir(fd) : nullptr;
    if (!directory) {
        const int saved = errno;
        if (fd >= 0)
            close(fd);
        message(error, capacity, "asset root open failed", saved);
        free(stack);
        free(path);
        asset_catalog_destroy(catalog);
        return nullptr;
    }
    const bool success =
        enumerate(catalog, directory, stack, path, max_files, max_depth, max_path_bytes, error, capacity);
    free(stack);
    free(path);
    if (!success) {
        asset_catalog_destroy(catalog);
        return nullptr;
    }
    sort_paths(catalog);
    return catalog;
}

void asset_catalog_destroy(AssetCatalog *catalog) {
    if (!catalog)
        return;
    for (uint32_t i = 0; i < catalog->count; ++i)
        free(catalog->paths[i]);
    free(catalog->paths);
    free(catalog);
}

uint32_t asset_catalog_count(const AssetCatalog *catalog) { return catalog ? catalog->count : 0; }

const char *const *asset_catalog_paths(const AssetCatalog *catalog) {
    return catalog ? catalog->paths : nullptr;
}

} // namespace veingine::assets
