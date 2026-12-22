#include "client_assets.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
bool ready(ClientAssets &a, assets::AssetHandle handle) {
    const auto start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 5000) {
        assets::asset_pump(a.server, 8);
        assets::AssetInfo info{};
        if (assets::asset_info(a.server, handle, &info) != assets::ASSET_OK)
            return false;
        if (!info.pending)
            return info.state == assets::ASSET_READY;
        SDL_Delay(1);
    }
    return false;
}
bool request(ClientAssets &a, assets::AssetTypeId type, const char *path, assets::AssetHandle *out) {
    const auto status = assets::asset_request(a.server, type, path, 0, out);
    if (status != assets::ASSET_OK || !ready(a, *out)) {
        fprintf(stderr, "Asset unavailable: %s\n", path);
        return false;
    }
    return true;
}
bool terrain_asset(ClientAssets &a) {
    const auto *c = client_content(a);
    const auto *cfg = client_config(a);
    if (!c || !cfg)
        return false;
    const auto &map = c->terrain;
    const uint64_t count = uint64_t(map.columns) * map.rows * 6;
    if (count > UINT32_MAX || count > SIZE_MAX / sizeof(assets::MeshVertex))
        return false;
    const auto bytes = assets::mesh_asset_size(size_t(count), 1, 0, false);
    if (!bytes || bytes > a.limits.max_host_bytes)
        return false;
    auto *vertices = static_cast<assets::MeshVertex *>(malloc(size_t(count) * sizeof(assets::MeshVertex)));
    auto *encoded = static_cast<uint8_t *>(malloc(bytes));
    bool ok = vertices && encoded;
    if (ok) {
        size_t out = 0;
        for (uint32_t z = 0; z < map.rows; ++z)
            for (uint32_t x = 0; x < map.columns; ++x) {
                const auto idx = x + z * map.columns;
                const uint16_t cost = map.costs[idx];
                const float *base = cost == 0  ? cfg->colors.blocked
                                    : cost > 1 ? cfg->colors.rough
                                               : cfg->colors.ground;
                // Material variation samples shared grid vertices, so equal-cost
                // adjacent cells have no artificial checkerboard seams.
                constexpr unsigned vx[]{0, 0, 1, 0, 1, 1}, vz[]{0, 1, 1, 0, 1, 0};
                const float px = float(x) * map.cell_size - c->map_width * .5f,
                            pz = float(z) * map.cell_size - c->map_depth * .5f;
                const float xx[] = {px, px, px + map.cell_size, px, px + map.cell_size, px + map.cell_size};
                const float zz[] = {pz, pz + map.cell_size, pz + map.cell_size, pz, pz + map.cell_size, pz};
                for (unsigned i = 0; i < 6; ++i) {
                    const uint64_t index =
                        uint64_t(x + vx[i]) + uint64_t(z + vz[i]) * (uint64_t(map.columns) + 1);
                    uint32_t hash = uint32_t(index) * UINT32_C(2654435761);
                    hash ^= hash >> 16;
                    const float variation = .90f + .20f * float(hash & 255) / 255;
                    vertices[out++] = {{xx[i], 0, zz[i]},
                                       {fminf(1, base[0] * variation), fminf(1, base[1] * variation),
                                        fminf(1, base[2] * variation)},
                                       {0, 1, 0}};
                }
            }
        ok = assets::mesh_asset_encode(encoded, bytes, vertices, size_t(count), 1, nullptr, 0, false);
    }
    free(vertices);
    if (ok)
        ok = assets::asset_request_memory(a.server, a.mesh_type, "generated/terrain.mesh", 0, encoded, bytes,
                                          &a.terrain) == assets::ASSET_OK &&
             ready(a, a.terrain);
    free(encoded);
    return ok;
}
bool minimap_asset(ClientAssets &a) {
    const auto *c = client_content(a);
    const auto *cfg = client_config(a);
    if (!c || !cfg)
        return false;
    const auto &map = c->terrain;
    const uint64_t count = uint64_t(map.columns) * map.rows;
    if (count > (SIZE_MAX - 8) / 4 || count * 4 + 8 > a.limits.max_host_bytes)
        return false;
    const size_t size = size_t(count) * 4 + 8;
    auto *data = static_cast<uint8_t *>(malloc(size));
    if (!data)
        return false;
    assets::write_u32_le(data, map.columns);
    assets::write_u32_le(data + 4, map.rows);
    for (size_t i = 0; i < count; ++i) {
        const auto cost = map.costs[i];
        const float *base = !cost ? cfg->colors.blocked : cost > 1 ? cfg->colors.rough : cfg->colors.ground;
        for (unsigned j = 0; j < 3; ++j)
            data[8 + i * 4 + j] = uint8_t(roundf(base[j] * 255));
        data[8 + i * 4 + 3] = 255;
    }
    const bool ok = assets::asset_request_memory(a.server, a.texture_type, "generated/minimap", 0, data, size,
                                                 &a.minimap) == assets::ASSET_OK &&
                    ready(a, a.minimap);
    free(data);
    return ok;
}

} // namespace
const Content *client_content(const ClientAssets &a) {
    return static_cast<const Content *>(assets::asset_get(a.server, a.content, a.content_type));
}
const ClientConfig *client_config(const ClientAssets &a) {
    return static_cast<const ClientConfig *>(assets::asset_get(a.server, a.config, a.config_type));
}
bool client_assets_create(ClientAssets *out, const char *root, const char *scenario,
                          const char *view_config) {
    if (!out || !root || !scenario || !view_config)
        return false;
    auto &a = *out; // Settings are borrowed by loader, so never move this object.
    a.server = assets::asset_server_create(
        {root, a.limits.max_entries + 6, 5, 8, 1, 1024, 16 * 1024 * 1024, 128 * 1024 * 1024, 4096});
    if (!a.server)
        return false;
    if (assets::asset_register(a.server, content_asset_loader(&a.limits), &a.content_type) !=
            assets::ASSET_OK ||
        assets::asset_register(a.server, client_config_loader(), &a.config_type) != assets::ASSET_OK ||
        assets::asset_register(a.server, renderer3d::mesh_file_asset_loader(&a.mesh_settings),
                               &a.mesh_type) != assets::ASSET_OK ||
        assets::asset_register(a.server, graphics::texture_asset_loader(&a.texture_settings),
                               &a.texture_type) != assets::ASSET_OK ||
        assets::asset_register(a.server, assets::raw_bytes_asset_loader(), &a.raw_type) != assets::ASSET_OK ||
        !request(a, a.content_type, scenario, &a.content) ||
        !request(a, a.config_type, view_config, &a.config))
        return false;
    const auto *c = client_content(a);
    if (!c)
        return false;
    a.actor_count = c->actor_count;
    a.building_count = c->building_count;
    a.actors = static_cast<assets::AssetHandle *>(calloc(a.actor_count, sizeof(assets::AssetHandle)));
    a.buildings = static_cast<assets::AssetHandle *>(calloc(a.building_count, sizeof(assets::AssetHandle)));
    if ((a.actor_count && !a.actors) || (a.building_count && !a.buildings))
        return false;
    char path[1024]{};
    // Copy each key while reading the server, release the borrowed pointer
    // before every request/pump publication boundary.
    for (uint32_t i = 0; i < a.actor_count; ++i) {
        const auto *def = client_content(a);
        const char *mesh = def->actors[i].mesh;
        if (strlen(mesh) >= sizeof(path))
            return false;
        strcpy(path, mesh);
        if (!request(a, a.mesh_type, path, &a.actors[i]))
            return false;
    }
    for (uint32_t i = 0; i < a.building_count; ++i) {
        const auto *def = client_content(a);
        const char *mesh = def->buildings[i].mesh;
        if (strlen(mesh) >= sizeof(path))
            return false;
        strcpy(path, mesh);
        if (!request(a, a.mesh_type, path, &a.buildings[i]))
            return false;
    }
    const auto *cfg = client_config(a);
    if (!cfg)
        return false;
    strcpy(path, cfg->ruin_mesh);
    if (!request(a, a.mesh_type, path, &a.ruin)) return false;
    cfg = client_config(a);
    if (!cfg) return false;
    strcpy(path, cfg->font);
    return request(a, a.raw_type, path, &a.font) && terrain_asset(a) && minimap_asset(a);
}
void client_assets_destroy(ClientAssets *a) {
    if (!a)
        return;
    assets::asset_server_destroy(a->server);
    free(a->actors);
    free(a->buildings);
    *a = {};
}
} // namespace veingine::examples::veinbash
