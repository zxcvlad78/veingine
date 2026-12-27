#pragma once
#include "fixture2d.hpp"
#include "veingine/physics/backend2d.hpp"
namespace veingine::physics::test {
inline bool same_contact_pair(const BackendContact2D &a,const BackendContact2D &b){
    return (a.a==b.a&&a.b==b.b)||(a.a==b.b&&a.b==b.a);
}
inline bool exact_contact_feature(const BackendContact2D &a,const BackendContact2D &b){
    return a.a==b.a&&a.b==b.b&&a.point.x==b.point.x&&a.point.y==b.point.y&&
        a.normal_a_to_b.x==b.normal_a_to_b.x&&a.normal_a_to_b.y==b.normal_a_to_b.y&&
        a.separation==b.separation&&a.normal_impulse==b.normal_impulse;
}
struct NativePairOracle {
    const BackendContact2D *points{};
    uint32_t count{},matched{};
    bool *seen{};
};
inline bool verify_native_representative(void *opaque,const BackendContact2D &p){
    auto &o=*static_cast<NativePairOracle *>(opaque);
    for(uint32_t i=0;i<o.count;++i)
        check(!o.seen[i]||!same_contact_pair(o.points[i],p),"native representative pair emitted once");
    for(uint32_t i=0;i<o.count;++i)if(exact_contact_feature(o.points[i],p)){
        o.seen[i]=true;++o.matched;return true;
    }
    check(false,"representative is an exact actual native witness");return false;
}
template<size_t N> uint32_t verify_native_pairs(const Backend2D &backend,void *context,const BackendContact2D (&points)[N],uint32_t count){
    check(count<=N,"native oracle capacity");
    bool seen[N]{};NativePairOracle oracle{points,count,0,seen};
    check(backend.contact_pairs&&backend.contact_pairs(context,verify_native_representative,&oracle),"pair traversal completed");
    for(uint32_t i=0;i<count;++i){
        bool found=false;
        for(uint32_t j=0;j<count;++j)if(seen[j]&&same_contact_pair(points[i],points[j])){found=true;break;}
        check(found,"every actual native pair has a representative");
    }
    return oracle.matched;
}
}
