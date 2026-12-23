#include "presentation/selection.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Selection: %s\n",label);exit(1);}}
static bool alive(void *,e::EcsEntity x){return x.generation==2||x.index==0;}
int main(){
    v::Selection s{};check(v::selection_create(&s,5,16,3),"create");
    e::EcsEntity a{0,1},b{4,1},c{7,2},d{4,2};
    check(v::selection_add(s,a)&&v::selection_add(s,b)&&v::selection_add(s,c)&&v::selection_add(s,c)&&s.count==3,"unique append");
    check(v::selection_promote(s,c)&&s.entries[0].index==7&&v::selection_contains(s,a),"promote keeps membership");
    check(v::selection_store(s,1)&&v::selection_remove(s,a)&&!v::selection_contains(s,a)&&s.count==2,"store/remove");
    check(v::selection_add(s,d)&&!v::selection_contains(s,b)&&v::selection_contains(s,d)&&s.count==2,"generation replacement");
    check(v::selection_recall(s,1,false,alive,nullptr)&&s.count==2&&v::selection_contains(s,a)&&v::selection_contains(s,c)&&!v::selection_contains(s,b),"prune stale on recall");
    check(v::selection_add(s,d)&&v::selection_store(s,2)&&v::selection_recall(s,1,true,alive,nullptr)&&s.count==3,"additive group no duplicates");
    v::selection_clear(s);check(!v::selection_contains(s,c)&&s.count==0&&!v::selection_recall(s,0,false,alive,nullptr),"clear and empty group");
    v::selection_destroy(&s);
    check(v::selection_create(&s,100000,100000,10),"100k group capacity");
    for(uint32_t i=0;i<100000;++i)check(v::selection_add(s,{i,2}),"bulk add");
    check(s.count==100000&&v::selection_store(s,0)&&v::selection_recall(s,0,false,alive,nullptr)&&s.count==100000,"100k linear recall");
    v::selection_destroy(&s);puts("selection, generational membership, control groups, 100k capacity PASS");
}
