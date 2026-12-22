#include "../benchmark_util.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer3d/camera.hpp"
#include "veingine/renderer3d/material.hpp"
#include "veingine/renderer3d/mesh.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
using namespace veingine::graphics;
using namespace veingine::platform;
using namespace veingine::renderer3d;
static int compare(const void *a, const void *b) {
    const auto x = *static_cast<const double *>(a), y = *static_cast<const double *>(b);
    return (x > y) - (x < y);
}
static void cube(TexturedVertex3D (&v)[24], uint32_t (&indices)[36]) {
    // Mathematical unit cube geometry: six faces, four independent UV/normal vertices each.
    const Vec3 corners[] = {{-.5f, -.5f, -.5f}, {.5f, -.5f, -.5f}, {.5f, .5f, -.5f}, {-.5f, .5f, -.5f},
                            {-.5f, -.5f, .5f},  {.5f, -.5f, .5f},  {.5f, .5f, .5f},  {-.5f, .5f, .5f}};
    const unsigned faces[][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 4, 7, 3},
                                 {1, 2, 6, 5}, {0, 1, 5, 4}, {3, 7, 6, 2}};
    const Vec3 normals[] = {{0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}};
    const float uv[][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    const unsigned triangles[] = {0, 1, 2, 0, 2, 3};
    for (unsigned f = 0; f < 6; ++f) {
        for (unsigned j = 0; j < 4; ++j) {
            const auto p = corners[faces[f][j]], n = normals[f];
            v[f * 4 + j] = {{{p.x, p.y, p.z}, {1, 1, 1}, {n.x, n.y, n.z}}, {uv[j][0], uv[j][1]}};
        }
        for (unsigned j = 0; j < 6; ++j)
            indices[f * 6 + j] = f * 4 + triangles[j];
    }
}
int main(int argc, char **argv) {
    uint32_t count = 128, frames = 120, side = 512;
    const char *capture = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--instances") && i + 1 < argc) {
            if (!veingine::examples::bounded_decimal(argv[++i], 100000, &count))
                return 2;
        } else if (!strcmp(argv[i], "--frames") && i + 1 < argc) {
            if (!veingine::examples::bounded_decimal(argv[++i], 10000, &frames))
                return 2;
        } else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            if (!veingine::examples::bounded_decimal(argv[++i], 2048, &side))
                return 2;
        } else if (!strcmp(argv[i], "--capture") && i + 1 < argc)
            capture = argv[++i];
        else
            return 2;
    }
    if (!count || !frames || !side)
        return 2;
    RenderError error{};
    WindowError window_error{};
    Window window{};
    if (!window_open(
            &window,
            {"Veingine 3D sample", static_cast<int>(side), static_cast<int>(side), 3, 3, 0, true, false},
            &window_error)) {
        fprintf(stderr, "%s\n", window_error.message);
        return 1;
    }
    RenderTarget target{};
    Mesh3D mesh{};
    LitProgram program{};
    Texture albedo{};
    auto *instances = static_cast<Instance3D *>(malloc(static_cast<size_t>(count) * sizeof(Instance3D)));
    auto *samples = static_cast<double *>(malloc(static_cast<size_t>(frames) * sizeof(double)));
    auto *pixels = static_cast<unsigned char *>(malloc(static_cast<size_t>(side) * side * 4));
    bool ok = false;
    do {
        if (!instances || !samples || !pixels)
            break;
        if (!target_create(&target, side, side, true, true, TextureFilter::nearest, &error) ||
            !mesh_create(&mesh, &error) || !lit_program_create(&program, &error))
            break;
        TexturedVertex3D vertices[24];
        uint32_t indices[36];
        cube(vertices, indices);
        const unsigned char color[] = {184, 132, 90, 255, 104, 75,  56, 255,
                                       104, 75,  56, 255, 184, 132, 90, 255};
        if (!texture_create(&albedo, 2, 2, TextureFormat::rgba8, TextureFilter::nearest, color, &error) ||
            !mesh_upload_textured(&mesh, vertices, 24, 1, indices, 36, BufferUsage::immutable, &error))
            break;
        const unsigned width = static_cast<unsigned>(ceilf(sqrtf(static_cast<float>(count))));
        const float extent = static_cast<float>(width) * 1.5f;
        for (unsigned i = 0; i < count; ++i) {
            const float x = static_cast<float>(i % width) * 1.5f - extent * .5f,
                        z = static_cast<float>(i / width) * 1.5f - extent * .5f;
            instances[i] = {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, 0, z, 1}};
        }
        if (!mesh_upload_instances(&mesh, instances, count, BufferUsage::immutable, &error))
            break;
        const View3D camera{{extent, extent, extent}, {0, 0, 0}, {0, 1, 0}, .86f, 1, .1f, extent * 5};
        Matrix4 view{};
        if (!camera3d_matrix(&view, camera))
            break;
        const float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        const DirectionalLightParams light{{-.5f, 1, .5f}, {.75f, .75f, .75f}, {.25f, .25f, .25f}};
        const Material3D mat{&albedo, {1, 1, 1, 1}};
        target_bind(&target);
        glEnable(GL_DEPTH_TEST);
        constexpr unsigned warmup = 20;
        bool rendered = true;
        for (unsigned i = 0; i < warmup + frames; ++i) {
            uint64_t start{};
            if (!veingine::examples::monotonic_ns(&start)) {
                snprintf(error.message, sizeof(error.message), "monotonic clock failed");
                rendered = false;
                break;
            }
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            if (!lit_draw(program, mesh, mat, light, nullptr, view.values, identity, 0, true, &error)) {
                rendered = false;
                break;
            }
            render_finish();
            uint64_t elapsed{};
            if (!veingine::examples::elapsed_ns(start, &elapsed)) {
                snprintf(error.message, sizeof(error.message), "monotonic clock failed");
                rendered = false;
                break;
            }
            if (i >= warmup)
                samples[i - warmup] = static_cast<double>(elapsed) / 1000000.0;
        }
        if (!rendered || !read_rgba({0, 0, static_cast<int>(side), static_cast<int>(side)}, pixels,
                                    static_cast<size_t>(side) * side * 4, &error))
            break;
        size_t visible = 0;
        for (size_t i = 0; i < static_cast<size_t>(side) * side; ++i)
            if (pixels[i * 4] || pixels[i * 4 + 1] || pixels[i * 4 + 2])
                ++visible;
        if (!visible) {
            fprintf(stderr, "rendered no pixels\n");
            break;
        }
        qsort(samples, frames, sizeof(double), compare);
        printf("%u indexed textured cubes, %ux%u, %u frames; nonclear pixels=%zu; p50=%.3f ms p95=%.3f ms "
               "(submit+GPU completion), instance bytes=%zu\n",
               count, side, side, frames, visible, samples[frames / 2], samples[(frames * 95 + 99) / 100 - 1],
               static_cast<size_t>(count) * sizeof(Instance3D));
        if (capture) {
            const size_t stride = static_cast<size_t>(side) * 4;
            for (unsigned y = 0; y < side / 2; ++y)
                for (size_t x = 0; x < stride; ++x) {
                    auto &a = pixels[y * stride + x], &b = pixels[(side - 1 - y) * stride + x];
                    const auto t = a;
                    a = b;
                    b = t;
                }
            SDL_Surface *surface =
                SDL_CreateSurfaceFrom(side, side, SDL_PIXELFORMAT_RGBA32, pixels, side * 4);
            const bool saved = surface && SDL_SaveBMP(surface, capture);
            SDL_DestroySurface(surface);
            if (!saved) {
                snprintf(error.message, sizeof(error.message), "capture failed: %s", SDL_GetError());
                break;
            }
        }
        ok = true;
    } while (false);
    if (!ok)
        fprintf(stderr, "3D sample failed: %s\n", error.message);
    free(instances);
    free(samples);
    free(pixels);
    texture_destroy(&albedo);
    lit_program_destroy(&program);
    mesh_destroy(&mesh);
    target_destroy(&target);
    window_close(&window);
    return ok ? 0 : 1;
}
