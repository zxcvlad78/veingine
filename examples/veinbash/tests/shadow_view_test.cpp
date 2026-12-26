#include "client/render/shadow_view.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace r=veingine::renderer3d;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"shadow view: %s\n",label);exit(1);}
}
int main(){
    v::ClientConfig cfg{};
    cfg.shadow_bias=.001f;
    cfg.shadow_cascades={3,{.65f,1.4f,2.1f},24,3,true};
    cfg.shadow_cascades.transition_fraction=.15f;
    const float heights[]{12,25,70};
    const r::Vec3 lights[]{{.4f,.8f,-.2f},{-.5f,.2f,.6f},{0,1,0}};
    r::CascadeShadowView result{};
    for(float height:heights){
        const r::View3D view{{18,height+2,9+height/tanf(1.04f)},{18,2,9},{0,1,0},.82f,1.6f,.15f,500};
        check(v::client_shadow_cascade_view(cfg,view,&result),"actual camera-relative depths");
        const double distance=hypot(double(view.eye.y)-view.target.y,double(view.eye.z)-view.target.z);
        check(result.count==3&&result.caster_extension==24&&result.margin==3&&result.bias==cfg.shadow_bias&&result.stabilize&&result.transition_fraction==.15f,
              "authored parameters retained");
        for(uint32_t i=0;i<result.count;++i)
            check(result.far_depth[i]==float(distance*cfg.shadow_cascades.target_distance_ratios[i]),"exact scaled depth");
        for(auto light:lights){
            r::ShadowCascades fit{};
            check(r::shadow_cascade_fit(&fit,view,light,result,1024)&&fit.count==result.count&&fit.blend_depths[0][0]<fit.far_depth[0]&&
                  fit.blend_depths[1][1]>fit.far_depth[1],"real fitted overlapping day/night light volume");
        }
    }
    unsigned char saved[sizeof(result)];memcpy(saved,&result,sizeof(result));
    const r::View3D small{{0,1,0},{0,0,0},{0,0,1},.8f,1,.1f,2};
    check(!v::client_shadow_cascade_view(cfg,small,&result)&&!memcmp(&result,saved,sizeof(result)),"far plane overflow preserves output");
    auto invalid=cfg;invalid.shadow_cascades.target_distance_ratios[1]=.65f;
    auto valid=small;valid.far_plane=20;
    check(!v::client_shadow_cascade_view(invalid,valid,&result)&&!memcmp(&result,saved,sizeof(result)),"duplicate split refused");
    invalid=cfg;invalid.shadow_cascades.target_distance_ratios[0]=.01f;
    check(!v::client_shadow_cascade_view(invalid,valid,&result),"first split before near refused");
    invalid=cfg;invalid.shadow_cascades.count=5;
    check(!v::client_shadow_cascade_view(invalid,valid,&result),"count bound");
    invalid=cfg;invalid.shadow_cascades.margin=NAN;
    check(!v::client_shadow_cascade_view(invalid,valid,&result),"nonfinite margin refused");
    invalid=cfg;invalid.shadow_cascades.transition_fraction=.5f;
    check(!v::client_shadow_cascade_view(invalid,valid,&result)&&!memcmp(&result,saved,sizeof(result)),"overlap bound");
    invalid=cfg;invalid.shadow_cascades.transition_fraction=NAN;
    check(!v::client_shadow_cascade_view(invalid,valid,&result),"invalid overlap finite check");
    valid.target=valid.eye;
    check(!v::client_shadow_cascade_view(cfg,valid,&result),"degenerate camera refused");
    invalid=cfg;invalid.shadow_cascades.count=0;
    check(!v::client_shadow_cascade_view(invalid,small,&result),"absence is not an implicit cascade");
    puts("Client shadow: 3 zoom heights x 3 real light fits; authored split validation and transactional output PASS");
}
