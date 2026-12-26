#pragma once
#include "view.hpp"
#include "../common/ui_widgets.hpp"
#include <stdio.h>
namespace veingine::tools::viewer {
namespace widgets=veingine::tools::widgets;
template<size_t N> bool sync_text(View &v,ecs::EcsEntity e,char (&buffer)[N],const char *text){
    if(strcmp(buffer,text)){snprintf(buffer,N,"%s",text);return widgets::set_text(v,e,buffer);}
    return true;
}
}
