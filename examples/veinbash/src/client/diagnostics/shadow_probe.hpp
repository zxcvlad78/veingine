#pragma once
#include "content/client_config.hpp"
#include "veingine/renderer3d/shadow.hpp"
#include <stdio.h>
namespace veingine::examples::veinbash {
// Diagnostic only: verify the completed actual pass matches the authored mode,
// log atlas dimensions, actual tile submissions and split depths.
inline bool shadow_probe(const ClientConfig &cfg,const renderer3d::ShadowPass *pass,const char *label){
    const auto *done=renderer3d::shadow_result(pass);
    const auto stats=renderer3d::shadow_stats(pass);
    const uint32_t count=cfg.shadow_cascades.count?cfg.shadow_cascades.count:1;
    if(!done||!done->target||!done->target->depth||!stats.submitted||!stats.draw_calls||
       bool(done->cascades)!=(count>1)||done->target->height!=int(cfg.shadow_resolution)||
       done->target->width!=int(cfg.shadow_resolution*count)||
       (done->cascades&&done->cascades->count!=count))return false;
    if(done->cascades){
        const auto &c=*done->cascades;
        const bool overlap=cfg.shadow_cascades.transition_fraction>0;
        for(uint32_t i=0;i<c.count;++i){
            const auto &range=c.blend_depths[i];
            if(overlap&&i+1<c.count){
                if(!(range[0]<c.far_depth[i]&&c.far_depth[i]<range[1]))return false;
            }else if(range[0]!=0||range[1]!=0)return false;
        }
    }
    printf("SHADOW_PROBE %s tiles=%u size=%dx%d submitted=%u culled=%u draws=%u triangles=%llu scratch=%zu splits=",
        label,count,done->target->width,done->target->height,stats.submitted,stats.culled,stats.draw_calls,
        (unsigned long long)stats.triangles,stats.allocated_bytes);
    if(done->cascades)for(uint32_t i=0;i<count;++i)printf("%s%.3f",i?",":"",done->cascades->far_depth[i]);
    else printf("legacy");
    printf(" overlaps=");
    if(done->cascades&&cfg.shadow_cascades.transition_fraction>0){
        for(uint32_t i=0;i+1<count;++i)
            printf("%s%.3f..%.3f",i?",":"",done->cascades->blend_depths[i][0],done->cascades->blend_depths[i][1]);
    }else printf("none");
    putchar('\n');return true;
}
}
