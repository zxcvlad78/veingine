#include "presentation/surface/ground_ring.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
void check(bool ok,const char *reason){if(!ok){fprintf(stderr,"ground ring: %s\n",reason);exit(1);}}
int main(){
    constexpr uint32_t side=4,capacity=8192,samples=32;
    uint16_t costs[side*side]{};float heights[(side+1)*(side+1)]{};
    for(auto &c:costs)c=1;
    for(uint32_t z=0;z<=side;++z)for(uint32_t x=0;x<=side;++x)heights[z*(side+1)+x]=float(x*z)*.15f;
    const v::TerrainDefinition terrain{side,side,1,costs,heights,2};
    v::GroundRingWidth widths[samples];for(auto &w:widths)w={.08f,.12f};
    const float color[]{.2f,.8f,.3f},outline[]{.01f,.02f,.01f};
    auto *vertices=static_cast<a::MeshVertex *>(malloc(capacity*sizeof(a::MeshVertex)));check(vertices,"allocate");
    uint32_t count{},budget=10000;
    check(v::ground_ring_append(terrain,0,0,1.3f,widths,samples,color,outline,vertices,capacity,&count,&budget)==v::GroundRingResult::ok&&count>samples*6&&count%3==0,"clipped geometry");
    for(uint32_t i=0;i<count;++i){const auto &p=vertices[i].position;float h{};check(v::terrain_sample(terrain,p[0],p[2],&h)&&fabsf(h-p[1])<.00001f,"matches native nonplanar height");}
    for(uint32_t i=0;i<count;i+=3){const auto *a=vertices[i].position,*b=vertices[i+1].position,*c=vertices[i+2].position;
        check((b[2]-a[2])*(c[0]-a[0])-(b[0]-a[0])*(c[2]-a[2])>=-1.e-7f,"upward triangle winding");}
    const auto prior=count,prior_budget=budget;
    check(v::ground_ring_append(terrain,0,0,1.3f,widths,samples,color,outline,vertices,count+2,&count,&budget)==v::GroundRingResult::limit&&count==prior&&budget==prior_budget,"atomic vertex exhaustion");
    budget=1;check(v::ground_ring_append(terrain,0,0,1.3f,widths,samples,color,outline,vertices,capacity,&count,&budget)==v::GroundRingResult::limit&&count==prior&&budget==1,"atomic work exhaustion");
    const v::BridgeDef bridge{1,1,3,3,5,1,true};auto deck=terrain;deck.bridges=&bridge;deck.bridge_count=1;
    count=0;budget=10000;
    check(v::ground_ring_append(deck,0,0,.7f,widths,samples,color,outline,vertices,capacity,&count,&budget)==v::GroundRingResult::ok&&count,"deck geometry");
    for(uint32_t i=0;i<count;++i)check(vertices[i].position[1]==5,"actual deck support");
    float h{};check(v::ground_ring_height(deck,0,0,&h)&&h==5,"width sampled from actual deck");
    free(vertices);printf("Ground rings: %u exact deck vertices, native terrain triangles, bounded atomic append PASS\n",count);
}
