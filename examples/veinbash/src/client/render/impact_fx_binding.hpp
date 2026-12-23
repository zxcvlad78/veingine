#pragma once
#include "content/content.hpp"
#include <string.h>

namespace veingine::examples::veinbash::impact_fx_detail {
struct Layout {
    const char *path;
    uint32_t capacity,columns,rows;
    int width,height;
};
struct Revisions { uint64_t definition,atlas; };
enum class Refresh { unchanged,rebuild,incompatible };
inline bool layout_valid(Layout l){
    return l.path&&*l.path&&l.capacity&&l.columns&&l.rows&&l.width>0&&l.height>0&&
           uint32_t(l.width)>=l.columns&&uint32_t(l.height)>=l.rows&&
           uint32_t(l.width)%l.columns==0&&uint32_t(l.height)%l.rows==0;
}
inline Refresh classify(Layout installed,Revisions current,Layout incoming,Revisions next){
    if(!next.definition||!next.atlas||!layout_valid(incoming)||
       strcmp(installed.path,incoming.path)||installed.capacity!=incoming.capacity||
       installed.columns!=incoming.columns||installed.rows!=incoming.rows||
       installed.width!=incoming.width||installed.height!=incoming.height)
        return Refresh::incompatible;
    return current.definition==next.definition&&current.atlas==next.atlas?
           Refresh::unchanged:Refresh::rebuild;
}
// Stage in caller scratch. A failure never touches the published map.
template <typename Effect>
bool map_resources(const Content &content,const Effect *effects,uint32_t count,uint32_t *scratch){
    if(!effects||!scratch||!content.resource_count)return false;
    for(uint32_t i=0;i<content.resource_count;++i)scratch[i]=UINT32_MAX;
    for(uint32_t i=0;i<count;++i){
        uint32_t resource{};
        if(!content_find_resource(content,effects[i].resource,&resource)||resource>=content.resource_count||
           scratch[resource]!=UINT32_MAX)return false;
        scratch[resource]=i;
    }
    return true;
}
} // namespace veingine::examples::veinbash::impact_fx_detail
