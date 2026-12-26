#include "box2d_internal.hpp"
#include "polygon_geometry2d.hpp"
#include <math.h>
#include <float.h>
namespace veingine::physics::detail {
namespace {
bool native_polygon(const Polygon2D &source,const Pose2D &pose,b2PolygonShape &shape){
    static_assert(polygon2d_vertex_limit<=b2_maxPolygonVertices);
    Polygon2D local{};
    if(!polygon2d_valid(source)||!detail::polygon_local2(source,pose,&local)||
        !detail::polygon_bounds2(local,b2_linearSlop,sqrtf(FLT_MAX)*.25f,nullptr))return false;
    b2Vec2 vertices[polygon2d_vertex_limit];
    for(uint32_t i=0;i<local.count;++i)vertices[i]=native(local.vertices[i]);
    // The native API may weld/reorder a hull. Only a cyclic change of
    // starting vertex of this already strictly convex author is permitted.
    // Validate before Set (native assertions for degenerate input) and
    // prove the exact authored vertex sequence survives the native hull.
    shape.Set(vertices,int32(local.count));
    if(shape.m_count!=int32(local.count)||!shape.Validate()||!shape.m_centroid.IsValid())return false;
    uint32_t first=0;while(first<local.count&&shape.m_vertices[0]!=vertices[first])++first;
    if(first==local.count)return false;
    for(uint32_t i=0;i<local.count;++i)
        if(shape.m_vertices[i]!=vertices[(i+first)%local.count]||!shape.m_normals[i].IsValid())return false;
    return true;
}
}
const b2Shape *native_shape(const BackendCompoundChild2D &child,b2PolygonShape &box,b2CircleShape &circle,b2EdgeShape &edge){
    const auto &c=child.collider;const auto &pose=child.local;
    if(!collider2d_valid(c)||!isfinite(pose.position.x)||!isfinite(pose.position.y)||!isfinite(pose.angle))return nullptr;
    if(c.shape==Shape2D::polygon)return child.polygon&&native_polygon(*child.polygon,pose,box)?&box:nullptr;
    if(child.polygon)return nullptr;
    if(c.shape==Shape2D::box){
        box.SetAsBox(c.dimensions.x,c.dimensions.y,native(pose.position),pose.angle);
        // Reject collapsed translated float polygons before native ComputeMass
        // (which requires positive area above native epsilon).
        for(int32 i=0;i<box.m_count;++i){
            const auto v=box.m_vertices[i],u=box.m_vertices[(i+1)%box.m_count],t=box.m_vertices[(i+2)%box.m_count];
            if(!v.IsValid()||!(b2Cross(u-v,t-u)>2*b2_epsilon))return nullptr;
        }
        return &box;
    }
    if(c.shape==Shape2D::circle){circle.m_p=native(pose.position);circle.m_radius=c.dimensions.x;return &circle;}
    if(c.shape!=Shape2D::edge)return nullptr;
    const b2Rot rotation(pose.angle);const auto center=native(pose.position),delta=b2Mul(rotation,b2Vec2(c.dimensions.x,0));
    const auto a=center-delta,b=center+delta;
    if(!a.IsValid()||!b.IsValid()||(a-b).LengthSquared()<b2_linearSlop*b2_linearSlop)return nullptr;
    edge.SetTwoSided(a,b);return &edge;
}
} // namespace veingine::physics::detail
