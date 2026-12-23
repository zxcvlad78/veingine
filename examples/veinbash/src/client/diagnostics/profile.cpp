#include "client/diagnostics/profile.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
namespace veingine::examples::veinbash {
namespace {
constexpr unsigned passes=unsigned(ProfileBoundary::count)-1;
int cmp(const void *a,const void *b) {
    const auto x=*static_cast<const uint64_t *>(a),y=*static_cast<const uint64_t *>(b);
    return (x>y)-(x<y);
}
}
bool profile_create(ClientProfile *p,size_t frames){
    if(!p||p->samples||!frames||frames>SIZE_MAX/sizeof(uint64_t)/passes)return false;
    p->samples=static_cast<uint64_t *>(calloc(frames*passes,sizeof(uint64_t)));
    if(!p->samples)return false;
    p->capacity=frames;
    glGenQueries(unsigned(ProfileBoundary::count),p->query);
    if(glGetError()!=GL_NO_ERROR){profile_destroy(p);return false;}
    return true;
}
void profile_destroy(ClientProfile *p){
    if(!p||!p->samples)return;
    glDeleteQueries(unsigned(ProfileBoundary::count),p->query);
    free(p->samples);*p={};
}
void profile_mark(const ClientProfile &p,ProfileBoundary b){
    if(p.samples&&p.count<p.capacity)glQueryCounter(p.query[unsigned(b)],GL_TIMESTAMP);
}
bool profile_collect(ClientProfile *p){
    if(!p||!p->samples||p->count>=p->capacity)return true;
    GLuint64 timestamps[unsigned(ProfileBoundary::count)]{};
    // Only explicit smoke profiling waits on the GPU. Normal game path never
    // creates timer queries or waits on them.
    for(unsigned i=0;i<unsigned(ProfileBoundary::count);++i)
        glGetQueryObjectui64v(p->query[i],GL_QUERY_RESULT,&timestamps[i]);
    if(glGetError()!=GL_NO_ERROR)return false;
    for(unsigned i=0;i<passes;++i){
        if(timestamps[i+1]<timestamps[i])return false;
        p->samples[size_t(i)*p->capacity+p->count]=timestamps[i+1]-timestamps[i];
    }
    ++p->count;return true;
}
void profile_report(ClientProfile *p){
    if(!p||!p->count)return;
    constexpr const char *names[]{"shadow","color","post","ui"};
    // The smoke first two frames include cold shaders/initial placement.
    const size_t warm=p->count>2?2:0,count=p->count-warm;
    printf("GPU timestamp profiling (%zu warm samples; no FPS claim):\n",count);
    for(unsigned i=0;i<passes;++i){
        auto *data=p->samples+size_t(i)*p->capacity+warm;
        qsort(data,count,sizeof(uint64_t),cmp);
        printf(" %s p50=%.3f ms p95=%.3f ms\n",names[i],data[(count-1)/2]/1e6,data[(count-1)*95/100]/1e6);
    }
}
}
