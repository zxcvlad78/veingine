#include "../benchmark_util.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer2d/instances.hpp"
#include "veingine/renderer2d/sprite.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
using namespace veingine::graphics;
using namespace veingine::platform;
using namespace veingine::renderer2d;
static int compare(const void *a, const void *b) {
    const auto x = *static_cast<const double *>(a), y = *static_cast<const double *>(b);
    return (x > y) - (x < y);
}
int main(int argc, char **argv) {
    uint32_t count = 10000, frames = 120, side = 512;
    bool instanced = false;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--instanced"))
            instanced = true;
        else if (!strcmp(argv[i], "--sprites") && i + 1 < argc) {
            if (!veingine::examples::bounded_decimal(argv[++i], 100000, &count))
                return 2;
        } else if (!strcmp(argv[i], "--frames") && i + 1 < argc) {
            if (!veingine::examples::bounded_decimal(argv[++i], 10000, &frames))
                return 2;
        } else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            if (!veingine::examples::bounded_decimal(argv[++i], 2048, &side))
                return 2;
        } else
            return 2;
    }
    if (!count || !frames || !side)
        return 2;
    RenderError error{};
    WindowError window_error{};
    Window window{};
    if (!window_open(
            &window,
            {"Veingine 2D sample", static_cast<int>(side), static_cast<int>(side), 3, 3, 0, true, false},
            &window_error)) {
        fprintf(stderr, "%s\n", window_error.message);
        return 1;
    }
    const char *vs = R"(#version 330 core
layout(location=0) in vec2 point;layout(location=1) in vec2 texcoord;layout(location=2) in vec4 color;
uniform vec2 viewport;out vec2 uv;out vec4 tint;
void main(){gl_Position=vec4(point.x/viewport.x*2-1,1-point.y/viewport.y*2,0,1);uv=texcoord;tint=color;})";
    const char *fs = R"(#version 330 core
in vec2 uv;in vec4 tint;uniform sampler2D atlas;out vec4 fragment;
void main(){fragment=texture(atlas,uv)*tint;})";
    const auto capacity = static_cast<size_t>(count) * 6;
    auto *vertices = instanced ? nullptr : static_cast<Vertex2D *>(malloc(capacity * sizeof(Vertex2D)));
    auto *instances =
        instanced ? static_cast<SpriteInstance *>(malloc(static_cast<size_t>(count) * sizeof(SpriteInstance)))
                  : nullptr;
    auto *pixels = static_cast<unsigned char *>(malloc(static_cast<size_t>(side) * side * 4));
    auto *samples = static_cast<double *>(malloc(static_cast<size_t>(frames) * sizeof(double)));
    auto *cpu_samples = static_cast<double *>(malloc(static_cast<size_t>(frames) * sizeof(double)));
    RenderTarget target{};
    Texture atlas{};
    Batch2D batch{};
    SpriteInstanceBatch instance_batch{};
    uint32_t program = 0;
    bool ok = false;
    do {
        if ((instanced ? !instances : !vertices) || !pixels || !samples || !cpu_samples)
            break;
        const unsigned char tex[] = {176, 105, 73,  255, 86,  120, 160, 255,
                                     102, 157, 122, 255, 204, 173, 104, 255};
        if (!target_create(&target, side, side, true, false, TextureFilter::nearest, &error) ||
            !texture_create(&atlas, 2, 2, TextureFormat::rgba8, TextureFilter::nearest, tex, &error) ||
            (instanced ? !sprite_instance_batch_create(&instance_batch, &error)
                       : (!shader_link_source(vs, fs, &program, &error) ||
                          !batch2d_create(&batch, program, &error))))
            break;
        target_bind(&target);
        const unsigned width = static_cast<unsigned>(ceilf(sqrtf(static_cast<float>(count))));
        const float spacing = static_cast<float>(side) / width;
        const View2D camera{{side * .5f, side * .5f}, {side * .5f, side * .5f}, 1, 0};
        SpriteBuffer buffer{vertices, 0, capacity};
        constexpr unsigned warmup = 20;
        bool rendered = true;
        for (unsigned frame = 0; frame < frames + warmup; ++frame) {
            sprite_reset(&buffer);
            uint64_t start{};
            if (!veingine::examples::monotonic_ns(&start)) {
                snprintf(error.message, sizeof(error.message), "monotonic clock failed");
                rendered = false;
                break;
            }
            for (unsigned i = 0; i < count; ++i) {
                const float x = static_cast<float>(i % width) * spacing,
                            y = static_cast<float>(i / width) * spacing;
                const float u = static_cast<float>(i % 2) * .5f, v = static_cast<float>((i / 2) % 2) * .5f;
                const Sprite sprite{{x, y},        {spacing * .96f, spacing * .96f},
                                    {.5f, .5f},    0,
                                    {u, v},        {u + .5f, v + .5f},
                                    {1, 1, 1, .9f}};
                if (instanced ? !sprite_instance_emit(sprite, &camera, instances + i)
                              : !sprite_push(&buffer, sprite, &camera)) {
                    rendered = false;
                    break;
                }
            }
            if (!rendered)
                break;
            uint64_t cpu{};
            if (!veingine::examples::elapsed_ns(start, &cpu) || !veingine::examples::monotonic_ns(&start)) {
                snprintf(error.message, sizeof(error.message), "monotonic clock failed");
                rendered = false;
                break;
            }
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            const Viewport viewport{0, 0, static_cast<int>(side), static_cast<int>(side)};
            const bool drew = instanced
                                  ? sprite_instance_batch_draw(&instance_batch, atlas.id, instances, count,
                                                               side, side, viewport, BlendMode::alpha, &error)
                                  : batch2d_draw(&batch, atlas.id, buffer.vertices, buffer.count, side, side,
                                                 viewport, &error);
            if (!drew) {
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
            if (frame >= warmup) {
                cpu_samples[frame - warmup] = static_cast<double>(cpu) / 1000000.0;
                samples[frame - warmup] = static_cast<double>(elapsed) / 1000000.0;
            }
        }
        if (!rendered || !read_rgba({0, 0, static_cast<int>(side), static_cast<int>(side)}, pixels,
                                    static_cast<size_t>(side) * side * 4, &error))
            break;
        size_t colored = 0;
        for (size_t i = 0; i < static_cast<size_t>(side) * side; ++i)
            if (pixels[i * 4] || pixels[i * 4 + 1] || pixels[i * 4 + 2])
                ++colored;
        if (!colored) {
            snprintf(error.message, sizeof(error.message), "rendered no pixels");
            break;
        }
        qsort(cpu_samples, frames, sizeof(double), compare);
        qsort(samples, frames, sizeof(double), compare);
        const auto p95 = (frames * 95 + 99) / 100 - 1;
        printf("%u visible atlas sprites, %ux%u, %u frames; nonclear pixels=%zu; CPU emit p50/p95 %.3f/%.3f "
               "ms; GPU submit+finish p50/p95 %.3f/%.3f ms; vertex bytes=%zu\n",
               count, side, side, frames, colored, cpu_samples[frames / 2], cpu_samples[p95],
               samples[frames / 2], samples[p95],
               instanced ? static_cast<size_t>(count) * sizeof(SpriteInstance) : capacity * sizeof(Vertex2D));
        ok = true;
    } while (false);
    if (!ok)
        fprintf(stderr, "2D sample failed: %s\n", error.message);
    free(vertices);
    free(instances);
    sprite_instance_batch_destroy(&instance_batch);
    free(pixels);
    free(samples);
    free(cpu_samples);
    batch2d_destroy(&batch);
    shader_destroy(&program);
    texture_destroy(&atlas);
    target_destroy(&target);
    window_close(&window);
    return ok ? 0 : 1;
}
