#include "veingine/ecs/access.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/scene/visibility.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

using namespace veingine::ecs;
using namespace veingine::scene;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Scene: %s\n", label);
        exit(1);
    }
}
static EcsEntity spawn(EcsWorld *w, const SceneComponents &ids, Transform t, EcsEntity parent = {}) {
    EcsEntity e{};
    Parent p{parent};
    check(ecs_spawn(w, {&ids.local, 1}, &e) == ECS_OK && ecs_set(w, e, ids.local, &t) == ECS_OK &&
              ecs_set(w, e, ids.parent, &p) == ECS_OK,
          "spawn required transforms");
    return e;
}
static Matrix4 matrix(EcsWorld *w, const SceneComponents &ids, EcsEntity e) {
    auto *g = static_cast<const GlobalTransform *>(ecs_get_const(w, e, ids.global));
    check(g, "global exists");
    return g->matrix;
}
static bool near(float a, float b) { return fabsf(a - b) < .001f; }
static uint64_t nanoseconds() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return uint64_t(t.tv_sec) * 1000000000 + uint64_t(t.tv_nsec);
}
static int compare_double(const void *a, const void *b) {
    const double x = *static_cast<const double *>(a), y = *static_cast<const double *>(b);
    return (x > y) - (x < y);
}
static void bench(uint32_t count) {
    auto *w = ecs_create({count, 8, 8});
    SceneComponents ids{};
    auto *h = hierarchy_create(count);
    check(w && h && scene_register(w, &ids) == ECS_OK, "benchmark allocation");
    EcsEntity root{};
    for (uint32_t i = 0; i < count; ++i) {
        Transform t{};
        t.translation = {float(i % 1000), 0, float(i / 1000)};
        const auto e = spawn(w, ids, t);
        if (!i)
            root = e;
    }
    const char *names[]{"identity roots", "rotated roots", "mixed (1% parented)"};
    constexpr unsigned warmup = 10, samples = 51;
    for (unsigned workload = 0; workload < 3; ++workload) {
        double times[samples]{};
        for (unsigned frame = 0; frame < warmup + samples; ++frame) {
            EcsQuery q{};
            EcsBatch batch{};
            check(ecs_query_begin(w, {&ids.local, 1}, {}, &q) == ECS_OK, "benchmark query");
            EcsStatus status{};
            while ((status = ecs_query_next(&q, &batch)) == ECS_OK) {
                size_t ls{}, ps{};
                auto *locals = static_cast<Transform *>(ecs_batch_column(&batch, ids.local, &ls));
                auto *parents = static_cast<Parent *>(ecs_batch_column(&batch, ids.parent, &ps));
                check(locals && parents && ls == sizeof(Transform) && ps == sizeof(Parent),
                      "benchmark columns");
                for (uint32_t i = 0; i < batch.count; ++i) {
                    locals[i].translation.x += .125f;
                    if (workload == 1)
                        locals[i].rotation = {0, float(i % 17 + 1) * .03f, 0, 1};
                    if (workload == 2 && frame == 0)
                        parents[i].entity =
                            (batch.entities[i].index != root.index && batch.entities[i].index % 100 == 0)
                                ? root
                                : EcsEntity{};
                }
            }
            check(status == ECS_END, "benchmark traversal");
            const uint64_t start = nanoseconds();
            check(hierarchy_update(h, w, ids) == HIERARCHY_OK, "benchmark hierarchy");
            const uint64_t elapsed = nanoseconds() - start;
            if (frame >= warmup)
                times[frame - warmup] = double(elapsed) / 1000000.0;
        }
        qsort(times, samples, sizeof(times[0]), compare_double);
        check(hierarchy_stats(h).nodes == count, "benchmark updated all nodes");
        printf("%s N=%u p50=%.3fms p95=%.3fms scratch=%zu B\n", names[workload], count, times[samples / 2],
               times[(samples * 95 + 99) / 100 - 1], hierarchy_stats(h).allocated_bytes);
    }
    hierarchy_destroy(h);
    ecs_destroy(w);
}
static void numerical_transforms(){
    // Exactly dependent binary32 columns: C=A+B. The previous naive double
    // determinant rounded the three large terms to a residual of -20480.
    Matrix4 m{{-5745743,1549656,6217578,0,5459774,4814011,-6941244,0,
               -285969,6363667,-723666,0,0,0,0,1}};
    check(matrix_affine(m)&&!matrix_invertible(m),"exactly dependent large float columns rejected");
    m.values[10]+=1;
    check(matrix_invertible(m),"nearby nonzero exact determinant preserved");
    uint32_t rng=91;
    auto next=[&](){rng=rng*1664525u+1013904223u;return int32_t(rng%16000001u)-8000000;};
    for(unsigned i=0;i<2000;++i){
        int32_t a[3]{next(),next(),next()},b[3]{next(),next(),next()};
        Matrix4 t{};t.values[15]=1;
        for(unsigned j=0;j<3;++j){t.values[j]=float(a[j]);t.values[4+j]=float(b[j]);t.values[8+j]=float(a[j]+b[j]);}
        check(!matrix_invertible(t),"random exact dependent matrix");
        if(int64_t(a[0])*b[1]-int64_t(a[1])*b[0]){
            t.values[10]+=1;
            check(matrix_invertible(t),"random adjacent exactly independent matrix");
        }
    }
    Matrix4 extreme{{FLT_MAX,0,0,0,-FLT_MAX,1,0,0,0,0,1,0,-FLT_MAX,0,0,1}};
    const auto vector=transform_vector(extreme,{2,2,0});
    const auto point=transform_point(extreme,{2,0,0});
    check(vector.x==0&&vector.y==2&&point.x==FLT_MAX,"representable cancellation without intermediate float overflow");
    check(isinf(transform_vector(extreme,{2,0,0}).x),"unrepresentable coordinate reported as infinity");
}
static void plane_projection(){
    const Matrix4 extreme{{FLT_MAX,0,9,0,-FLT_MAX,1,7,0,4,0,1,0,-FLT_MAX,0,0,1}};
    PlaneXY out{};
    check(transform_xy_plane(extreme,2,0,2,-3,&out)&&out.origin[0]==FLT_MAX&&
          isinf(out.axis_x[0])&&out.axis_x[0]>0&&isinf(out.axis_y[0])&&out.axis_y[0]>0&&
          out.axis_x[1]==0&&out.axis_y[1]==-3,"plane cancellation and independent basis overflow");
    const auto preserved=out;
    auto bad=extreme;bad.values[10]=NAN;
    check(!transform_xy_plane(bad,1,1,1,1,&out)&&!memcmp(&out,&preserved,sizeof(out))&&
          !transform_xy_plane(extreme,INFINITY,0,1,1,&out)&&!transform_xy_plane(extreme,0,0,1,1,nullptr),
          "invalid affine/input/output fails before plane publication");
    uint32_t rng=0x9e3779b9;
    auto next=[&](){rng=rng*1664525u+1013904223u;return rng;};
    auto scalar=[&](){
        // Generate finite binary32 values over a broad exponent/sign range.
        uint32_t bits=next();if((bits&0x7f800000u)==0x7f800000u)bits&=~0x00800000u;
        float value;memcpy(&value,&bits,sizeof(value));return value;
    };
    for(unsigned i=0;i<20000;++i){
        Matrix4 m{};
        for(unsigned j=0;j<16;++j)if(j%4!=3)m.values[j]=scalar();
        m.values[15]=1;
        const float x=scalar(),y=scalar(),sx=scalar(),sy=scalar();
        check(transform_xy_plane(m,x,y,sx,sy,&out),"valid arbitrary affine plane");
        const auto origin=transform_point(m,{x,y,0});
        const auto ax=transform_vector(m,{sx,0,0}),ay=transform_vector(m,{0,sy,0});
        check(out.origin[0]==origin.x&&out.origin[1]==origin.y&&
              out.axis_x[0]==ax.x&&out.axis_x[1]==ax.y&&out.axis_y[0]==ay.x&&out.axis_y[1]==ay.y,
              "plane differential vs 3D point/vector");
    }
}
static void registration_atomic(){
    auto *w=ecs_create({4,3,4});check(w,"scene limited registry");
    SceneComponents ids{91,92,93,94};const auto before=ecs_stats(w);
    check(scene_register(w,&ids)==ECS_LIMIT&&ids.local==91&&ids.global==92&&ids.parent==93&&ids.visibility==94&&
          ecs_stats(w).components==before.components&&ecs_stats(w).allocated_bytes==before.allocated_bytes,
          "failed scene registration leaves no component or dependency");
    EcsComponent c{};
    check(ecs_register(w,{sizeof(int),alignof(int),ECS_ARCHETYPE},&c)==ECS_OK&&c==0,"registry remained reusable");
    ecs_destroy(w);
}
static void batch_transactions() {
    auto *w = ecs_create({16, 8, 8});
    auto *h = hierarchy_create(16);
    SceneComponents ids{};
    EcsComponent marker_a{}, marker_b{};
    check(w && h && scene_register(w, &ids) == ECS_OK &&
              ecs_register(w, {sizeof(uint32_t), alignof(uint32_t), ECS_ARCHETYPE}, &marker_a) == ECS_OK &&
              ecs_register(w, {sizeof(uint32_t), alignof(uint32_t), ECS_ARCHETYPE}, &marker_b) == ECS_OK,
          "multi-archetype hierarchy fixture");
    constexpr unsigned count = 6;
    EcsEntity entities[count]{};
    Transform local[count]{};
    Matrix4 original[count]{};
    for (unsigned i = 0; i < count; ++i) {
        local[i].translation.x = float(i + 1);
        entities[i] = spawn(w, ids, local[i]);
    }
    const uint32_t marker = 1;
    check(ecs_add(w, entities[2], marker_a, &marker) == ECS_OK &&
              ecs_add(w, entities[3], marker_a, &marker) == ECS_OK &&
              ecs_add(w, entities[4], marker_b, &marker) == ECS_OK &&
              ecs_add(w, entities[5], marker_b, &marker) == ECS_OK,
          "three query batches");
    // Root-only publication covers all batches. A real quaternion with a
    // negative/nonunit scalar still denotes identity; preserve signed scales.
    local[0].rotation = {0, 0, 0, -3};
    local[0].scale = {-2, 3, 4};
    check(ecs_set(w, entities[0], ids.local, &local[0]) == ECS_OK &&
              hierarchy_update(h, w, ids) == HIERARCHY_OK,
          "root-only dense publish");
    for (unsigned i = 0; i < count; ++i) {
        original[i] = matrix(w, ids, entities[i]);
        check(original[i].values[12] == local[i].translation.x, "all batches committed");
    }
    check(original[0].values[0] == -2 && original[0].values[5] == 3 && original[0].values[10] == 4,
          "identity quaternion preserves nonuniform signed scale");
    // A bad transform in the final batch must reject all publication ranges.
    local[0].translation.x = 100;
    local[5].rotation = {0, 0, 0, 0};
    check(ecs_set(w, entities[0], ids.local, &local[0]) == ECS_OK &&
              ecs_set(w, entities[5], ids.local, &local[5]) == ECS_OK &&
              hierarchy_update(h, w, ids) == HIERARCHY_INVALID,
          "late invalid root rejected transactionally");
    for (unsigned i = 0; i < count; ++i) {
        auto after = matrix(w, ids, entities[i]);
        check(!memcmp(&after, &original[i], sizeof(after)), "no partial root publication");
    }
    local[5].rotation = {0, 0, 0, 1};
    local[0].translation.x = 1;
    local[0].scale = {1, 1, 1};
    const Parent parent5{entities[5]}, parent0{entities[0]}, none{};
    check(ecs_set(w, entities[5], ids.local, &local[5]) == ECS_OK &&
              ecs_set(w, entities[0], ids.local, &local[0]) == ECS_OK &&
              ecs_set(w, entities[0], ids.parent, &parent5) == ECS_OK &&
              ecs_set(w, entities[3], ids.parent, &parent0) == ECS_OK &&
              hierarchy_update(h, w, ids) == HIERARCHY_OK,
          "expand ranges backwards and compose cross-batch parents");
    check(matrix(w, ids, entities[0]).values[12] == 7 && matrix(w, ids, entities[3]).values[12] == 11 &&
              matrix(w, ids, entities[5]).values[12] == 6,
          "parent after child and grandchild in distinct batches");
    for (unsigned i = 0; i < count; ++i)
        original[i] = matrix(w, ids, entities[i]);
    check(ecs_set(w, entities[5], ids.parent, &parent0) == ECS_OK &&
              hierarchy_update(h, w, ids) == HIERARCHY_CYCLE,
          "cross-batch cycle rejected");
    for (unsigned i = 0; i < count; ++i) {
        auto after = matrix(w, ids, entities[i]);
        check(!memcmp(&after, &original[i], sizeof(after)), "no partial parented publication");
    }
    check(ecs_set(w, entities[5], ids.parent, &none) == ECS_OK &&
              ecs_set(w, entities[0], ids.parent, &none) == ECS_OK &&
              ecs_set(w, entities[3], ids.parent, &none) == ECS_OK &&
              hierarchy_update(h, w, ids) == HIERARCHY_OK && matrix(w, ids, entities[3]).values[12] == 4,
          "return to root-only range staging");
    hierarchy_destroy(h);
    ecs_destroy(w);
}
static void visibility_batch_parity(EcsWorld *w,const SceneComponents &ids,bool empty=true){
    EcsQuery q{};check(ecs_query_begin(w,{&ids.parent,1},{},&q)==ECS_OK,"visibility batch query");
    EcsBatch batch{};EcsStatus status{};uint32_t count=0;
    while((status=ecs_query_next(&q,&batch))==ECS_OK){
        VisibilityBatch view{};check(scene_visibility_batch(batch,ids,&view)&&(view.visibility.count==0)==empty,"borrow validated parent column and pool presence");
        for(uint32_t i=0;i<batch.count;++i){
            check(scene_visible_at(view,i)==scene_visible(w,batch.entities[i],ids),"borrowed visibility parity");++count;
        }
        check(!scene_visible_at(view,batch.count),"out of range invisible");
        auto forged=ids;forged.visibility=ids.parent;
        check(!scene_visibility_batch(batch,forged,&view)&&!scene_visible_at(view,0),"invalid descriptor clears borrow");
        auto bad=batch;EcsEntity detached{};bad.entities=&detached;
        check(!scene_visibility_batch(bad,ids,&view)&&!scene_visible_at(view,0),"forged entity row rejected");
    }
    check(status==ECS_END&&count>0,"all parent rows compared");
}
static void stale_visibility_batch(EcsWorld *w,const SceneComponents &ids,EcsEntity entity){
    EcsQuery q{};EcsBatch batch{};VisibilityBatch view{};
    check(ecs_query_begin(w,{&ids.parent,1},{},&q)==ECS_OK&&ecs_query_next(&q,&batch)==ECS_OK&&
          scene_visibility_batch(batch,ids,&view),"prepare actual live batch");
    Visibility hidden{false};check(ecs_add(w,entity,ids.visibility,&hidden)==ECS_OK,"invalidate structure");
    check(!scene_visibility_batch(batch,ids,&view)&&!scene_visible_at(view,0),"stale batch preparation fails closed");
    check(ecs_remove(w,entity,ids.visibility)==ECS_OK,"restore stale test");
}
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--benchmark")) {
        bench(100000);
        return 0;
    }
    auto *w = ecs_create({32, 8, 8});
    SceneComponents ids{};
    check(w && scene_register(w, &ids) == ECS_OK && scene_components_valid(w, ids), "register");
    auto *h = hierarchy_create(32);
    check(h, "create");
    Transform root{};
    root.translation = {5, 0, 0};
    root.rotation = {0, 0, 1, 1};
    root.scale = {2, 2, 2};
    auto p = spawn(w, ids, root);
    Transform local{};
    local.translation = {1, 0, 0};
    auto e = spawn(w, ids, local, p);
    auto child = spawn(w, ids, local, e);
    check(scene_visible(w, p, ids) && scene_visible(w, e, ids) && scene_visible(w, child, ids), "absent visibility on live entity");
    visibility_batch_parity(w,ids);stale_visibility_batch(w,ids,p);
    Visibility hidden{false};
    check(ecs_add(w, e, ids.visibility, &hidden) == ECS_OK && !scene_visible(w, e, ids) && !scene_visible(w, child, ids) &&
              ecs_remove(w, e, ids.visibility) == ECS_OK && scene_visible(w, e, ids) && scene_visible(w, child, ids),
          "visibility toggles");
    check(ecs_add(w,e,ids.visibility,&hidden)==ECS_OK,"hidden batch");visibility_batch_parity(w,ids,false);
    check(ecs_remove(w,e,ids.visibility)==ECS_OK,"restore visibility");
    visibility_batch_parity(w,ids,true);
    // A nonempty pool can change existing payload without structural change.
    // The prepared path must read actual current local/ancestor visibility.
    const Visibility shown{true};check(ecs_add(w,e,ids.visibility,&shown)==ECS_OK,"present visible value");
    EcsQuery live_query{};EcsBatch live_batch{};bool saw_child=false;
    check(ecs_query_begin(w,{&ids.parent,1},{},&live_query)==ECS_OK,"present pool query");
    while(ecs_query_next(&live_query,&live_batch)==ECS_OK){
        VisibilityBatch view{};check(scene_visibility_batch(live_batch,ids,&view)&&view.visibility.count>0,"nonempty pool borrow");
        for(uint32_t row=0;row<live_batch.count;++row)if(live_batch.entities[row]==child){
            check(scene_visible_at(view,row)&&ecs_set(w,e,ids.visibility,&hidden)==ECS_OK&&
                  !scene_visible_at(view,row)&&ecs_set(w,e,ids.visibility,&shown)==ECS_OK&&scene_visible_at(view,row),
                  "same borrow observes current ancestor payload");
            saw_child=true;
        }
    }
    check(saw_child&&ecs_remove(w,e,ids.visibility)==ECS_OK,"empty pool restored");
    visibility_batch_parity(w,ids,true);
#ifdef VEINGINE_ECS_CHECK_ACCESS
    const EcsAccess access[]{{ids.local,EcsAccessMode::Read},{ids.global,EcsAccessMode::Write},{ids.parent,EcsAccessMode::Read}};
    EcsAccessScope scope{};
    check(ecs_lock_structure(w)&&ecs_access_begin(&scope,w,access,3),"minimal hierarchy declarations");
    check(hierarchy_update(h,w,ids)==HIERARCHY_OK&&ecs_access_end(&scope),"hierarchy only reads local and parent columns");
    ecs_unlock_structure(w);
    const EcsAccess reads[]{{ids.parent,EcsAccessMode::Read},{ids.visibility,EcsAccessMode::Read}};
    check(ecs_lock_structure(w)&&ecs_access_begin(&scope,w,reads,2),"minimal visibility declarations");
    visibility_batch_parity(w,ids);check(ecs_access_end(&scope),"visibility declared access");ecs_unlock_structure(w);
    EcsQuery vq{};EcsBatch vb{};VisibilityBatch vv{};
    check(ecs_query_begin(w,{&ids.parent,1},{},&vq)==ECS_OK&&ecs_query_next(&vq,&vb)==ECS_OK,"visibility batch before scope");
    const EcsAccess wrong[]{{ids.visibility,EcsAccessMode::Read}};
    check(ecs_lock_structure(w)&&ecs_access_begin(&scope,w,wrong,1),"unapproved parent read scope");
    check(!scene_visibility_batch(vb,ids,&vv)&&!ecs_access_end(&scope),"undeclared parent read rejected");ecs_unlock_structure(w);
    const EcsAccess missing_visibility[]{{ids.parent,EcsAccessMode::Read}};
    check(ecs_lock_structure(w)&&ecs_access_begin(&scope,w,missing_visibility,1),"undeclared visibility scope");
    check(!scene_visibility_batch(vb,ids,&vv)&&!scene_visible_at(vv,0)&&!ecs_access_end(&scope),
          "empty sparse pool still requires declared visibility read at borrow");
    ecs_unlock_structure(w);
#else
    check(hierarchy_update(h, w, ids) == HIERARCHY_OK, "hierarchy update");
#endif
    const auto c = matrix(w, ids, child);
    check(near(c.values[12], 5) && near(c.values[13], 4), "rotation/scale inherited");
    EcsComponent oversized{};
    check(ecs_register(w, {sizeof(Transform) + 32, alignof(Transform), ECS_ARCHETYPE}, &oversized) == ECS_OK,
          "register malformed mapping descriptor");
    auto forged = ids;
    forged.local = oversized;
    check(!scene_components_valid(w, forged) && hierarchy_update(h, w, forged) == HIERARCHY_INVALID &&
              near(matrix(w, ids, child).values[13], 4),
          "oversized local descriptor rejected before traversal");
    forged = ids;
    forged.visibility = ids.parent;
    check(!scene_components_valid(w, forged) && !scene_visible(w, p, forged),
          "forged visibility mapping rejected");
    auto bytes = hierarchy_stats(h).allocated_bytes;
    Parent cycle{child};
    check(ecs_set(w, p, ids.parent, &cycle) == ECS_OK && hierarchy_update(h, w, ids) == HIERARCHY_CYCLE && !scene_visible(w,child,ids) &&
              near(matrix(w, ids, child).values[13], 4),
          "cycle does not publish");
    visibility_batch_parity(w,ids);
    Parent no_parent{};
    check(ecs_set(w, p, ids.parent, &no_parent) == ECS_OK && ecs_despawn(w, p) == ECS_OK &&
              hierarchy_update(h, w, ids) == HIERARCHY_INVALID && !scene_visible(w,child,ids),
          "stale parent rejected");
    visibility_batch_parity(w,ids);
    check(!scene_visible(w, p, ids) && !scene_visible(w, {}, ids), "invalid and stale entities invisible");
    auto reused = spawn(w, ids, Transform{});
    check(!scene_visible(w, p, ids) && scene_visible(w, reused, ids) && reused.index == p.index &&
              reused.generation != p.generation && hierarchy_update(h, w, ids) == HIERARCHY_INVALID,
          "generation validated");
    visibility_batch_parity(w,ids);
    check(ecs_set(w, e, ids.parent, &no_parent) == ECS_OK && hierarchy_update(h, w, ids) == HIERARCHY_OK &&
              near(matrix(w, ids, child).values[12], 2) && hierarchy_stats(h).allocated_bytes == bytes,
          "reparent updates matrix without allocations");
    check(ecs_remove(w, e, ids.global) == ECS_OK && hierarchy_update(h, w, ids) == HIERARCHY_INVALID,
          "missing computed dependency rejected");
    hierarchy_destroy(h);
    ecs_destroy(w);
    numerical_transforms();
    registration_atomic();plane_projection();
    batch_transactions();
    puts("Scene transform/hierarchy passed");
}
