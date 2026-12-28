#include "veingine/renderer3d/point_light.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace r=veingine::renderer3d;
#define CHECK(expr) do{if(!(expr)){fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#expr);return 1;}}while(0)
int main(){
    float data[r::point_light_floats]{};
    const r::PointLightParams valid{{1,-2,3},4,{.25f,1,2},.5f};
    const float expected[]{1,-2,3,4,.25f,1,2,.5f};
    CHECK(r::point_light_pack(data,valid)&&!memcmp(data,expected,sizeof(data)));
    CHECK(!r::point_light_pack(nullptr,valid));
    for(unsigned i=0;i<3;++i){
        auto invalid=valid;invalid.position[i]=NAN;
        CHECK(!r::point_light_pack(data,invalid)&&!memcmp(data,expected,sizeof(data)));
        invalid=valid;invalid.intensity[i]=-1;
        CHECK(!r::point_light_pack(data,invalid)&&!memcmp(data,expected,sizeof(data)));
        invalid=valid;invalid.intensity[i]=INFINITY;
        CHECK(!r::point_light_pack(data,invalid)&&!memcmp(data,expected,sizeof(data)));
    }
    const float invalid_radii[]{0,-1,NAN,INFINITY,5,FLT_TRUE_MIN};
    for(float radius:invalid_radii){
        auto invalid=valid;invalid.source_radius=radius;
        CHECK(!r::point_light_pack(data,invalid)&&!memcmp(data,expected,sizeof(data)));
    }
    const float invalid_ranges[]{0,-1,INFINITY,NAN};
    for(float range:invalid_ranges){
        auto invalid=valid;invalid.range=range;
        CHECK(!r::point_light_pack(data,invalid)&&!memcmp(data,expected,sizeof(data)));
    }
    auto invalid=valid;invalid.intensity[0]=FLT_MAX;invalid.source_radius=.25f;
    CHECK(!r::point_light_pack(data,invalid)&&!memcmp(data,expected,sizeof(data)));
    auto dark=valid;dark.intensity[0]=dark.intensity[1]=dark.intensity[2]=0;
    dark.source_radius=FLT_MIN;CHECK(r::point_light_pack(data,dark)&&data[4]==0&&data[7]==FLT_MIN);
    CHECK(r::point_light_pack(data,valid)&&!memcmp(data,expected,sizeof(data)));
    return 0;
}
