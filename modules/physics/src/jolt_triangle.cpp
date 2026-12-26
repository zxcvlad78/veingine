#include "jolt_internal.hpp"
#include "triangle_geometry.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <float.h>
#include <limits.h>
#include <math.h>

namespace veingine::physics::jolt_detail {
bool triangle_input(const Collider3D &c,const assets::MeshData &mesh,uint32_t max_vertices,uint32_t max_triangles){
    const auto count=mesh.index_count?mesh.index_count:mesh.count;
    return c.shape==Shape3D::triangle_mesh&&collider_valid(c)&&c.convex_margin==0&&mesh.frames==1&&
        mesh.vertices&&mesh.count>=3&&mesh.count<=max_vertices&&mesh.count<=INT_MAX&&
        count>=3&&count%3==0&&count<=INT_MAX&&count/3<=max_triangles&&(!mesh.index_count||mesh.indices);
}
namespace {
bool native_triangle_valid(const JPH::Float3 *v,double min_extent,double vertex_error=0){
    return detail::triangle_geometry_valid({v[0].x,v[0].y,v[0].z},{v[1].x,v[1].y,v[1].z},{v[2].x,v[2].y,v[2].z},min_extent,vertex_error);
}
}
// Exact shared position indexing across OBJ/UV seams. Never move a vertex or
// bridge a gap using an implicit spatial tolerance. All scratch is cold per
// distinct source revision, released before native bodies are installed.
JPH::RefConst<JPH::Shape> make_triangle(const Context &c,const assets::MeshData &mesh){
    JPH::MeshShapeSettings settings;
    const auto count=mesh.index_count?mesh.index_count:mesh.count;
    JPH::AABox referenced;
    {
        JPH::Array<uint32_t> sorted(mesh.count),remap(mesh.count);
        for(uint32_t i=0;i<mesh.count;++i){
            const auto *v=assets::mesh_vertex(mesh,i).position;
            for(uint32_t j=0;j<3;++j)if(!isfinite(v[j])||fabsf(v[j])>c.limits.max_extent)return {};
            sorted[i]=i;
        }
        algorithm::heap_sort(sorted.data(),mesh.count,[&](uint32_t a,uint32_t b){
            const auto *x=assets::mesh_vertex(mesh,a).position,*y=assets::mesh_vertex(mesh,b).position;
            for(uint32_t j=0;j<3;++j)if(x[j]!=y[j])return x[j]<y[j];
            return a<b;
        });
        for(const auto i:sorted){
            const auto *v=assets::mesh_vertex(mesh,i).position;
            if(settings.mTriangleVertices.empty()||settings.mTriangleVertices.back().x!=v[0]||
               settings.mTriangleVertices.back().y!=v[1]||settings.mTriangleVertices.back().z!=v[2])
                settings.mTriangleVertices.emplace_back(v[0],v[1],v[2]);
            remap[i]=uint32_t(settings.mTriangleVertices.size()-1);
        }
        settings.mIndexedTriangles.resize(count/3);
        for(uint32_t i=0;i<count;i+=3){
            uint32_t ids[3]{};
            for(uint32_t j=0;j<3;++j){
                const auto idx=mesh.index_count?mesh.indices[i+j]:i+j;
                if(idx>=mesh.count)return {};
                ids[j]=remap[idx];referenced.Encapsulate(JPH::Vec3(settings.mTriangleVertices[ids[j]]));
            }
            settings.mIndexedTriangles[i/3]=JPH::IndexedTriangle(ids[0],ids[1],ids[2],0);
        }
    }
    // Jolt 5.7's vertex codec stores 21 bits/axis over referenced bounds.
    // Bound a vertex's quantization error conservatively (two full bins
    // plus float arithmetic roundoff). Refuse a source whose face winding
    // cannot survive that bound; no persistent per-triangle mapping needed.
    constexpr double bins=(1u<<21)-1;
    double error_squared=0;
    for(uint32_t j=0;j<3;++j){
        const double lo=referenced.mMin[j],hi=referenced.mMax[j];
        const double error=2*(hi-lo)/bins+8*FLT_EPSILON*fmax(1.,fmax(fabs(lo),fabs(hi)));
        error_squared+=error*error;
    }
    const double vertex_error=sqrt(error_squared);
    for(const auto &triangle:settings.mIndexedTriangles){
        const JPH::Float3 points[]{settings.mTriangleVertices[triangle.mIdx[0]],settings.mTriangleVertices[triangle.mIdx[1]],settings.mTriangleVertices[triangle.mIdx[2]]};
        if(!native_triangle_valid(points,c.limits.min_extent,vertex_error))return {};
    }
    // Do not call Sanitize: it silently removes triangles that collapse
    // under native compression. Create reports that failure instead.
    const auto result=settings.Create();
    if(!result.IsValid())return {};
    JPH::RefConst<JPH::Shape> shape=result.Get().GetPtr();
    // SDK packs vertices at 21 bits/axis. Check the actual decoded surface
    // survives and that no triangle was discarded; not just its AABB.
    JPH::Shape::GetTrianglesContext context;
    shape->GetTrianglesStart(context,shape->GetLocalBounds(),JPH::Vec3::sZero(),JPH::Quat::sIdentity(),JPH::Vec3::sOne());
    constexpr int batch=JPH::Shape::cGetTrianglesMinTrianglesRequested;
    JPH::Float3 decoded[3*batch];
    uint32_t visited=0;
    for(;;){
        const int n=shape->GetTrianglesNext(context,batch,decoded);
        if(n<0||uint32_t(n)>count/3-visited)return {};
        if(!n)break;
        for(int i=0;i<n;++i)if(!native_triangle_valid(decoded+3*i,c.limits.min_extent))return {};
        visited+=uint32_t(n);
    }
    return visited==count/3?shape:JPH::RefConst<JPH::Shape>{};
}
} // namespace veingine::physics::jolt_detail
