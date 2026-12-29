#include "veingine/assets/chain2d.hpp"
#include "veingine/assets/binary.hpp"
#include "internal.hpp"
#include "veingine/memory/byte_range.hpp"
#include <math.h>
#include <float.h>
#include <limits.h>

namespace veingine::assets {
namespace {
constexpr size_t header_bytes=28;
bool finite(ChainPoint2D p){return isfinite(p.x)&&isfinite(p.y);}
bool zero(ChainPoint2D p){return p.x==0&&p.y==0;}
double dist2(ChainPoint2D a,ChainPoint2D b){const double x=double(a.x)-b.x,y=double(a.y)-b.y;return x*x+y*y;}
double turn(ChainPoint2D a,ChainPoint2D b,ChainPoint2D c){
    return (double(b.x)-a.x)*(double(c.y)-a.y)-(double(b.y)-a.y)*(double(c.x)-a.x);
}
bool in_box(ChainPoint2D a,ChainPoint2D b,ChainPoint2D p){
    return p.x>=fminf(a.x,b.x)&&p.x<=fmaxf(a.x,b.x)&&p.y>=fminf(a.y,b.y)&&p.y<=fmaxf(a.y,b.y);
}
bool crosses(ChainPoint2D a,ChainPoint2D b,ChainPoint2D c,ChainPoint2D d){
    if(fmaxf(a.x,b.x)<fminf(c.x,d.x)||fmaxf(c.x,d.x)<fminf(a.x,b.x)||
       fmaxf(a.y,b.y)<fminf(c.y,d.y)||fmaxf(c.y,d.y)<fminf(a.y,b.y))return false;
    const auto ab_c=turn(a,b,c),ab_d=turn(a,b,d),cd_a=turn(c,d,a),cd_b=turn(c,d,b);
    return (ab_c==0&&in_box(a,b,c))||(ab_d==0&&in_box(a,b,d))||
        (cd_a==0&&in_box(c,d,a))||(cd_b==0&&in_box(c,d,b))||
        (((ab_c>0&&ab_d<0)||(ab_c<0&&ab_d>0))&&((cd_a>0&&cd_b<0)||(cd_a<0&&cd_b>0)));
}
bool counts_valid(uint32_t n,ChainKind2D kind,const ChainImportLimits2D &limits){
    if(!chain2d_asset_size(n)||n>limits.max_vertices||
       (kind!=ChainKind2D::open&&kind!=ChainKind2D::loop)||n<(kind==ChainKind2D::loop?3u:2u))return false;
    return true;
}
bool validate(ChainData2D *p,const ChainImportLimits2D &limits){
    if(!p||!p->vertices||!counts_valid(p->count,p->kind,limits))return false;
    const auto &v=*p;const bool loop=v.kind==ChainKind2D::loop;
    if(loop&&(!zero(v.previous)||!zero(v.next)))return false;
    const uint32_t edges=v.count+(loop?0u:1u);
    // Open ghost extensions participate in topology validation, but are
    // never emitted as collidable segments. No hidden endpoint repair.
    const auto point=[&](uint32_t i){
        if(loop)return v.vertices[i%v.count];
        if(!i)return v.previous;
        return i<=v.count?v.vertices[i-1]:v.next;
    };
    double radius=0,min_edge=DBL_MAX;
    bool increasing_x=true,decreasing_x=true,increasing_y=true,decreasing_y=true;
    for(uint32_t i=0;i<edges;++i){
        const auto a=point(i),b=point(i+1);
        if(!finite(a)||!finite(b))return false;
        radius=fmax(radius,fmax(dist2(a,{}),dist2(b,{})));
        const auto d=dist2(a,b);
        const float dx=b.x-a.x,dy=b.y-a.y,native_squared=dx*dx+dy*dy;
        if(!isfinite(native_squared)||native_squared<=FLT_MIN)return false;
        min_edge=fmin(min_edge,fmin(d,double(native_squared)));
        increasing_x&=b.x>a.x;decreasing_x&=b.x<a.x;
        increasing_y&=b.y>a.y;decreasing_y&=b.y<a.y;
        if(i+1<edges||loop){
            const auto c=point((i+2)%(loop?edges:edges+1));
            // Adjacent segments may continue collinearly, not reverse or overlap.
            if(turn(a,b,c)==0&&((double(a.x)-b.x)*(double(c.x)-b.x)+(double(a.y)-b.y)*(double(c.y)-b.y))>0)return false;
        }
    }
    // Strict monotonicity on either axis proves nonadjacent segments
    // disjoint. Long terrain strips thus have linear import cost; other
    // paths require an explicit bounded quadratic topology check.
    if(loop||!(increasing_x||decreasing_x||increasing_y||decreasing_y)){
        if(uint64_t(edges)*(edges-1)/2>limits.max_segment_pairs)return false;
        for(uint32_t i=0;i<edges;++i)for(uint32_t j=i+2;j<edges;++j){
            if(loop&&!i&&j==edges-1)continue;
            if(crosses(point(i),point(i+1),point(j),point(j+1)))return false;
        }
    }
    p->min_edge_squared=min_edge;p->radius_squared=radius;return true;
}
ChainPoint2D read_point(const uint8_t *p){return {read_f32_le(p),read_f32_le(p+4)};}
void write_point(uint8_t *p,ChainPoint2D v){write_f32_le(p,v.x);write_f32_le(p+4,v.y);}
AssetError decode(const AssetInput &in,AssetArena *arena,void *user,void **out){
    if(!out||!arena||!user||!in.bytes||in.size<header_bytes)return {ASSET_INVALID,0};
    const auto *b=in.bytes;const auto kind=ChainKind2D(read_u32_le(b+4));const uint32_t n=read_u32_le(b+8);
    const auto &limits=*static_cast<const ChainImportLimits2D *>(user);
    if(read_u32_le(b)!=1||chain2d_asset_size(n)!=in.size||!counts_valid(n,kind,limits))return {ASSET_DECODE,0};
    auto *data=static_cast<ChainData2D *>(asset_allocate(arena,sizeof(ChainData2D),alignof(ChainData2D)));
    if(!data)return {asset_allocation_status(arena),0};
    auto *points=static_cast<ChainPoint2D *>(asset_allocate(arena,size_t(n)*sizeof(ChainPoint2D),alignof(ChainPoint2D)));
    if(!points)return {asset_allocation_status(arena),0};
    for(uint32_t i=0;i<n;++i)points[i]=read_point(b+header_bytes+size_t(i)*8);
    *data={points,n,kind,read_point(b+12),read_point(b+20)};
    if(!validate(data,limits))return {ASSET_DECODE,0};
    *out=data;return {ASSET_OK,0};
}
}
size_t chain2d_asset_size(uint32_t count){
    return count>=2&&count<uint32_t(INT_MAX)&&count<=(size_t(PTRDIFF_MAX)-header_bytes)/8?header_bytes+size_t(count)*8:0;
}
bool chain2d_asset_encode(void *output,size_t capacity,const ChainData2D &input,const ChainImportLimits2D &limits){
    auto validated=input;const auto n=chain2d_asset_size(input.count);
    if(!n||!output||capacity<n||!input.vertices||
        !memory::disjoint(output,n,input.vertices,size_t(input.count)*sizeof(ChainPoint2D))||
        !validate(&validated,limits))return false;
    auto *p=static_cast<uint8_t *>(output);
    write_u32_le(p,1);write_u32_le(p+4,uint32_t(validated.kind));write_u32_le(p+8,validated.count);
    write_point(p+12,validated.previous);write_point(p+20,validated.next);
    for(uint32_t i=0;i<validated.count;++i)write_point(p+header_bytes+size_t(i)*8,validated.vertices[i]);
    return true;
}
const void *chain2d_source_tag(){static const char tag{};return &tag;}
AssetLoader chain2d_source_loader(ChainImportLimits2D *limits){return {decode,nullptr,nullptr,limits,chain2d_source_tag()};}
} // namespace veingine::assets
