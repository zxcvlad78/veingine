#include "veingine/spatial/grid.hpp"
#include <float.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

using namespace veingine::spatial;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Spatial grid: %s\n", label);
        exit(EXIT_FAILURE);
    }
}
#if defined(VEINGINE_TEST_WRAP_SPATIAL_ALLOC)
static uint32_t fail_countdown;
static bool fail_alloc() { return fail_countdown && --fail_countdown == 0; }
extern "C" void *__real_malloc(size_t);
extern "C" void *__real_calloc(size_t, size_t);
extern "C" void *__wrap_malloc(size_t n) { return fail_alloc() ? nullptr : __real_malloc(n); }
extern "C" void *__wrap_calloc(size_t n, size_t s) { return fail_alloc() ? nullptr : __real_calloc(n, s); }
#endif
static bool same(Point a, Point b) { return a.key == b.key && a.x == b.x && a.z == b.z; }
static bool inside(Point p, float x, float z, float r) {
    const double dx = double(p.x) - x, dz = double(p.z) - z;
    return dx * dx + dz * dz <= double(r) * r;
}
static void bounds() {
    check(!grid_create({0, 0, 0, 1, 1, 1}) && !grid_create({0, 0, 1, 0, 1, 1}) &&
              !grid_create({0, 0, 1, 1, 0, 1}) && !grid_create({0, 0, 1, 1, 1, 0}) &&
              !grid_create({0, 0, 1, UINT32_MAX, 2, 1}) && !grid_create({NAN, 0, 1, 1, 1, 1}) &&
              !grid_create({0, INFINITY, 1, 1, 1, 1}) && !grid_create({0, 0, INFINITY, 1, 1, 1}) &&
              !grid_create({FLT_MAX, 0, 1, 1, 1, 1}),
          "reject invalid and overflowing grid dimensions");
#if defined(VEINGINE_TEST_WRAP_SPATIAL_ALLOC)
    for (uint32_t allocation = 1; allocation <= 4; ++allocation) {
        fail_countdown = allocation;
        check(!grid_create({0, 0, 1, 4, 4, 8}), "all create OOM paths reject and clean up");
        fail_countdown = 0;
    }
#endif
    Grid *g = grid_create({-FLT_MAX, -FLT_MAX, FLT_MAX, 2, 2, 4});
    check(g, "finite extreme grid");
    const Point points[]{{1, -FLT_MAX, 0}, {2, 0, 0}, {3, FLT_MAX / 2, FLT_MAX / 2}};
    check(grid_rebuild(g, points, 3) == SPATIAL_OK, "extreme finite positions");
    check(grid_contains(g, -FLT_MAX, -FLT_MAX) && grid_contains(g, FLT_MAX/2, FLT_MAX/2) &&
              !grid_contains(g, FLT_MAX, 0) && !grid_contains(g, 0, FLT_MAX) &&
              !grid_contains(g, NAN, 0) && !grid_contains(g, 0, INFINITY) && !grid_contains(nullptr, 0, 0),
          "shared position validation covers half-open extreme bounds");
    Point out[3]{};
    auto q = grid_query_radius(g, 0, 0, FLT_MAX, out, 3);
    check(q.status == SPATIAL_OK && q.matched == 3 && q.written == 3,
          "large distance squares computed without float overflow");
    q = grid_query_radius(g, FLT_MAX, 0, FLT_MAX, out, 3);
    check(q.matched == 2, "outside center with large radius rejects distance > radius");
    grid_destroy(g);
    check(grid_stats(nullptr).points == 0 && grid_stats(nullptr).allocated_bytes == 0, "null stats");
    grid_destroy(nullptr);
}
struct Visit {
    const Grid *grid;
    const Point *expected;
    uint32_t count, expected_count, stop_after;
};
static bool visit_match(const Point *p, void *opaque) {
    auto &v = *static_cast<Visit *>(opaque);
    check(v.count < v.expected_count && same(*p, v.expected[v.count++]), "visitor stable order");
    const auto nested = grid_query_radius(v.grid, p->x, p->z, 0, nullptr, 0);
    check(nested.status == SPATIAL_OK && nested.matched >= 1, "visitor nested read-only query");
    return v.count != v.stop_after;
}
static void deterministic() {
    auto *g = grid_create({-2, -2, 1, 4, 4, 9});
    check(g, "create");
    const auto bytes = grid_stats(g).allocated_bytes;
    check(grid_stats(g).cells == 16 && grid_stats(g).points == 0 &&
              grid_query_radius(g, 0, 0, 1, nullptr, 0).matched == 0,
          "empty new grid");
    Point input[]{{20, .25f, .25f}, {10, -.5f, -.5f}, {21, .75f, 0}, {30, 1, 0}, {0, 0, -1},
                  {40, -1, 0},      {50, 1, 1},       {60, -2, -2},  {20, 0, 0}};
    const Point expected[]{input[1], input[4], input[5], input[0], input[2], input[8], input[3]};
    check(grid_rebuild(g, input, 9) == SPATIAL_OK, "rebuild");
    input[0] = {999, 999, 999};
    Point out[9]{};
    auto q = grid_query_radius(g, 0, 0, 1, out, 9);
    check(q.status == SPATIAL_OK && q.written == 7 && q.matched == 7, "circle boundary and duplicate keys");
    for (uint32_t i = 0; i < q.written; ++i)
        check(same(out[i], expected[i]), "row-major stable ordering and owned snapshot");
    out[2] = {12345, 99, 99};
    q = grid_query_radius(g, 0, 0, 1, out, 2);
    check(q.status == SPATIAL_LIMIT && q.written == 2 && q.matched == 7 && same(out[0], expected[0]) &&
              same(out[1], expected[1]) && out[2].key == 12345,
          "bounded output returns exact total and unmodified suffix");
    q = grid_query_radius(g, 0, 0, 1, nullptr, 0);
    check(q.status == SPATIAL_OK && !q.written && q.matched == 7, "count-only");
    q = grid_query_radius(g, 0, 0, 0, out, 9);
    check(q.matched == 1 && same(out[0], expected[5]), "zero radius");
    q = grid_query_radius(g, -3, -2, 1, out, 9);
    check(q.matched == 1 && out[0].key == 60, "outside center touches minimum boundary");
    check(grid_query_radius(g, 100, 100, 1, nullptr, 0).matched == 0 &&
              grid_query_radius(g, NAN, 0, 1, out, 1).status == SPATIAL_INVALID &&
              grid_query_radius(g, 0, INFINITY, 1, out, 1).status == SPATIAL_INVALID &&
              grid_query_radius(g, 0, 0, -1, out, 1).status == SPATIAL_INVALID &&
              grid_query_radius(g, 0, 0, NAN, out, 1).status == SPATIAL_INVALID &&
              grid_query_radius(g, 0, 0, 1, nullptr, 1).status == SPATIAL_INVALID,
          "empty and invalid queries");
    Visit v{g, expected, 0, 7, 3};
    auto result = grid_visit_radius(g, 0, 0, 1, visit_match, &v);
    check(result.status == SPATIAL_OK && result.stopped && result.visited == 3 && v.count == 3,
          "visitor early stop");
    v = {g, expected, 0, 7, 0};
    result = grid_visit_radius(g, 0, 0, 1, visit_match, &v);
    check(result.status == SPATIAL_OK && !result.stopped && result.visited == 7 && v.count == 7 &&
              grid_visit_radius(g, 0, 0, 1, nullptr, nullptr).status == SPATIAL_INVALID,
          "complete visitor and null callback");
    const Point upper[]{{7, 0, 0}, {8, 2, 0}};
    const Point invalid[]{{8, 0, 0}, {9, 0, NAN}};
    check(grid_contains(g,-2,-2) && grid_contains(g,nextafterf(2,-INFINITY),0) &&
              !grid_contains(g,2,0) && !grid_contains(g,0,2) && !grid_contains(g,nextafterf(-2,-INFINITY),0),
          "same finite half-open bounds as rebuild");
    check(grid_rebuild(g, upper, 2) == SPATIAL_INVALID && grid_rebuild(g, invalid, 2) == SPATIAL_INVALID &&
              grid_rebuild(g, input, 10) == SPATIAL_LIMIT && grid_rebuild(g, nullptr, 1) == SPATIAL_INVALID &&
              grid_query_radius(g, 0, 0, 1, nullptr, 0).matched == 7 && grid_stats(g).points == 9,
          "failed rebuild retains prior snapshot");
    check(grid_rebuild(g, nullptr, 0) == SPATIAL_OK && grid_stats(g).points == 0 &&
              grid_query_radius(g, 0, 0, 1, nullptr, 0).matched == 0 &&
              grid_rebuild(g, expected, 7) == SPATIAL_OK && grid_stats(g).allocated_bytes == bytes,
          "clear and rebuild reuse storage");
    grid_destroy(g);
}
struct Ordered {
    Point point;
    uint32_t cell, sequence;
};
static int by_cell(const void *a, const void *b) {
    const auto &x = *static_cast<const Ordered *>(a), &y = *static_cast<const Ordered *>(b);
    if (x.cell != y.cell)
        return x.cell < y.cell ? -1 : 1;
    return (x.sequence > y.sequence) - (x.sequence < y.sequence);
}
static uint32_t random_value(uint32_t &state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}
struct QueryCheck {
    const Grid *grid;
    const Ordered *reference;
    uint32_t count, seed;
    bool ok;
};
static void *queries(void *opaque) {
    auto &c = *static_cast<QueryCheck *>(opaque);
    constexpr uint32_t cap = 32;
    Point expected[cap], actual[cap];
    for (uint32_t i = 0; i < 200; ++i) {
        const float x = float(int(random_value(c.seed) % 400) - 200) * .1f;
        const float z = float(int(random_value(c.seed) % 400) - 200) * .1f;
        const float radius = float(random_value(c.seed) % 130) * .1f;
        uint32_t n = 0;
        for (uint32_t j = 0; j < c.count; ++j) {
            const Point p = c.reference[j].point;
            if (inside(p, x, z, radius)) {
                if (n < cap)
                    expected[n] = p;
                ++n;
            }
        }
        const auto result = grid_query_radius(c.grid, x, z, radius, actual, cap);
        const uint32_t written = n < cap ? n : cap;
        if (result.matched != n || result.written != written ||
            result.status != (n > cap ? SPATIAL_LIMIT : SPATIAL_OK))
            return nullptr;
        for (uint32_t j = 0; j < written; ++j)
            if (!same(expected[j], actual[j]))
                return nullptr;
    }
    c.ok = true;
    return nullptr;
}
static void random_oracle() {
    constexpr uint32_t count = 1024, cols = 31, rows = 23;
    constexpr float min_x = -9.25f, min_z = -7.5f, size = .61f;
    auto *g = grid_create({min_x, min_z, size, cols, rows, count});
    check(g, "random grid");
    Point p[count]{};
    Ordered reference[count]{};
    uint32_t seed = 0x12345678;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t x = random_value(seed) % cols, z = random_value(seed) % rows;
        const float fx = .1f + float(random_value(seed) % 801) * .001f;
        const float fz = .1f + float(random_value(seed) % 801) * .001f;
        p[i] = {i % 167, min_x + (float(x) + fx) * size, min_z + (float(z) + fz) * size};
        reference[i] = {p[i], z * cols + x, i};
    }
    qsort(reference, count, sizeof(Ordered), by_cell);
    check(grid_rebuild(g, p, count) == SPATIAL_OK, "random rebuild");
    QueryCheck checks[]{{g, reference, count, 0x255ab1, false},
                        {g, reference, count, 0x074316, false},
                        {g, reference, count, 0x239ca1, false}};
    pthread_t workers[2]{};
    check(!pthread_create(&workers[0], nullptr, queries, &checks[0]) &&
              !pthread_create(&workers[1], nullptr, queries, &checks[1]),
          "concurrent readers");
    queries(&checks[2]);
    check(!pthread_join(workers[0], nullptr) && !pthread_join(workers[1], nullptr) && checks[0].ok &&
              checks[1].ok && checks[2].ok,
          "600 concurrent spatial queries match stable brute-force oracle");
    grid_destroy(g);
}
static bool number(const char *text, uint32_t limit, uint32_t *out) {
    uint32_t n = 0;
    if (!text || !*text)
        return false;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9')
            return false;
        const uint32_t digit = static_cast<uint32_t>(*text - '0');
        if (n > limit / 10 || (n == limit / 10 && digit > limit % 10))
            return false;
        n = n * 10 + digit;
    }
    if (!n)
        return false;
    *out = n;
    return true;
}
static uint64_t now_ns() {
    timespec t{};
    check(clock_gettime(CLOCK_MONOTONIC, &t) == 0 && t.tv_sec >= 0 && t.tv_nsec >= 0 &&
              t.tv_nsec < 1000000000L &&
              uint64_t(t.tv_sec) <= (UINT64_MAX - uint64_t(t.tv_nsec)) / 1000000000,
          "benchmark clock");
    return uint64_t(t.tv_sec) * 1000000000 + uint64_t(t.tv_nsec);
}
static int compare_time(const void *a, const void *b) {
    const auto x = *static_cast<const uint64_t *>(a), y = *static_cast<const uint64_t *>(b);
    return (x > y) - (x < y);
}
static bool count_visit(const Point *, void *context) {
    ++*static_cast<uint64_t *>(context);
    return true;
}
static void benchmark(uint32_t count, uint32_t query_count, uint32_t side, uint32_t radius) {
    constexpr uint32_t samples = 12, warmup = 2;
    auto *g = grid_create({0, 0, 1, side, side, count});
    auto *points = static_cast<Point *>(malloc(size_t(count) * sizeof(Point)));
    check(g && points, "benchmark allocation");
    const size_t bytes = grid_stats(g).allocated_bytes;
    uint32_t seed = 0x918257f2;
    for (uint32_t i = 0; i < count; ++i) {
        const float x = float(random_value(seed) % side) + .25f;
        const float z = float(random_value(seed) % side) + .25f;
        points[i] = {i, x, z};
    }
    uint64_t rebuild[samples]{}, query[samples]{}, hits = 0;
    for (uint32_t sample = 0; sample < samples + warmup; ++sample) {
        // Move every point deterministically, crossing grid cell boundaries.
        for (uint32_t i = 0; i < count; ++i) {
            auto &p = points[i];
            p.x += .25f;
            p.z += .5f;
            if (p.x >= side)
                p.x -= side;
            if (p.z >= side)
                p.z -= side;
        }
        const auto before = now_ns();
        check(grid_rebuild(g, points, count) == SPATIAL_OK, "benchmark rebuild");
        const auto built = now_ns();
        hits = 0;
        for (uint32_t i = 0; i < query_count; ++i) {
            const auto &p = points[i % count];
            const auto result = grid_visit_radius(g, p.x, p.z, float(radius), count_visit, &hits);
            check(result.status == SPATIAL_OK && !result.stopped && result.visited, "benchmark visit");
        }
        const auto finished = now_ns();
        check(built >= before && finished >= built && grid_stats(g).allocated_bytes == bytes,
              "timing and memory");
        if (sample >= warmup) {
            rebuild[sample - warmup] = built - before;
            query[sample - warmup] = finished - built;
        }
        // Independent brute force subset after each measured frame.
        for (uint32_t i = 0; i < 3 && i < count; ++i) {
            const auto &p = points[i];
            uint32_t n = 0;
            for (uint32_t j = 0; j < count; ++j)
                n += inside(points[j], p.x, p.z, float(radius));
            check(grid_query_radius(g, p.x, p.z, float(radius), nullptr, 0).matched == n, "benchmark oracle");
        }
    }
    qsort(rebuild, samples, sizeof(uint64_t), compare_time);
    qsort(query, samples, sizeof(uint64_t), compare_time);
    printf("Spatial %u points, %u local radius-%u queries, %u x %u cells, last hits %llu, bytes %zu\n"
           "Rebuild p50/p95 %.3f/%.3f ms; total queries p50/p95 %.3f/%.3f ms (synthetic, single thread)\n",
           count, query_count, radius, side, side, (unsigned long long)hits, bytes, rebuild[5] / 1e6,
           rebuild[11] / 1e6, query[5] / 1e6, query[11] / 1e6);
    free(points);
    grid_destroy(g);
}
int main(int argc, char **argv) {
    if (argc == 6 && !strcmp(argv[1], "--benchmark")) {
        uint32_t count{}, query_count{}, side{}, radius{};
        if (!number(argv[2], 1000000, &count) || !number(argv[3], 1000000, &query_count) ||
            !number(argv[4], 2048, &side) || !number(argv[5], 64, &radius))
            return EXIT_FAILURE;
        // Bound expected local candidate work for the uniform synthetic
        // distribution. This is a benchmark safety limit, not a grid limit.
        const uint64_t diameter = uint64_t(radius) * 2 + 2;
        const uint64_t span = diameter < side ? diameter : side;
        if (uint64_t(count) * query_count * span * span > UINT64_C(100000000) * side * side) {
            fprintf(stderr, "Spatial benchmark: requested density/query count is too high\n");
            return EXIT_FAILURE;
        }
        benchmark(count, query_count, side, radius);
        return EXIT_SUCCESS;
    }
    check(argc == 1, "usage: --benchmark POINTS QUERIES SIDE RADIUS");
    bounds();
    deterministic();
    random_oracle();
    puts("Spatial grid: bounds, allocation failures, transactional rebuild, stable exact radius queries and "
         "concurrent readers passed");
}
