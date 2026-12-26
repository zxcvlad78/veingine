#include "native_query_fixture.h"
#include "veingine/ecsdb/native_plugin.h"
#include <stddef.h>
#include <string.h>

/* Real C11 consumer of the versioned API. All field definitions stay in the
 * C++ schema; the fixture knows the expected portable u32 wire representation. */
static uint32_t decode(const unsigned char *p){
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static uint32_t index_of(const vng_ecsdb_api_v1 *api,const char *key,uint64_t size,uint32_t *out){
    uint64_t wire=0;
    return api->component_find(api->context,key,out,&wire)==VNG_OK&&wire==size;
}
static vng_status attach(void *user,const vng_ecsdb_api_v1 *api){
    QueryProbe *p=(QueryProbe *)user;
    if(!vng_ecsdb_api_as_v2(api)||!(api->capabilities&VNG_ECSDB_QUERY))return VNG_INVALID;
    p->api=api;p->attached++;
    if(!index_of(api,"score",4,&p->score)||!index_of(api,"tag",0,&p->tag)||
       !index_of(api,"mark",4,&p->mark)||!index_of(api,"blocked",0,&p->blocked)||
       !index_of(api,"hidden",0,&p->hidden))return VNG_INVALID;
    return VNG_OK;
}
static vng_status visit(void *user,const vng_entity *entities,const void *wire,uint32_t count,uint64_t row_bytes){
    QueryProbe *p=(QueryProbe *)user;const vng_ecsdb_api_v1 *api=p->api;
    if(!count||count>p->capacity||!entities)return VNG_INVALID;
    const unsigned char *bytes=(const unsigned char *)wire;
    if((p->mode==QUERY_PROJECT||p->mode==QUERY_SPARSE||p->mode==QUERY_MIXED_SPARSE||p->mode==QUERY_ENCODE_FAIL)&&
       (!bytes||row_bytes!=4))return VNG_INVALID;
    if((p->mode==QUERY_UNBATCHED||p->mode==QUERY_TAG||p->mode==QUERY_ALL||
        p->mode==QUERY_VISITOR_STOP||p->mode==QUERY_VISITOR_FAIL)&&(bytes||row_bytes))return VNG_INVALID;
    p->batches++;
    for(uint32_t i=0;i<count;++i){
        const vng_entity e=entities[i];
        if(!e.session||e.index>=p->entity_limit||!e.generation)return VNG_INVALID;
        if(!p->session)p->session=e.session;
        if(e.session!=p->session)return VNG_INVALID;
        QueryExpected *expected=p->expected+e.index;
        if(!expected->selected||expected->seen||expected->generation!=e.generation)return VNG_INVALID;
        expected->seen=1;
        uint32_t value=0;
        if(p->mode==QUERY_UNBATCHED){
            unsigned char one[4];
            if(api->entity_read(api->context,e,p->score,one,4)!=VNG_OK)return VNG_INVALID;
            value=decode(one);
        }else if(p->mode==QUERY_PROJECT||p->mode==QUERY_SPARSE||p->mode==QUERY_MIXED_SPARSE||p->mode==QUERY_ENCODE_FAIL){
            value=decode(bytes+(size_t)i*4);
        }else if(p->mode==QUERY_TAG&&api->entity_read(api->context,e,p->tag,0,0)!=VNG_OK)return VNG_INVALID;
        if(value!=expected->value)return VNG_INVALID;
        p->sum+=value;p->visited++;
        p->saved=e;
    }
    if(!p->profile&&!p->guard_checks&&(api->capabilities&(VNG_ECSDB_COMPOSE|VNG_ECSDB_WRITE|VNG_ECSDB_DESPAWN))==
       (VNG_ECSDB_COMPOSE|VNG_ECSDB_WRITE|VNG_ECSDB_DESPAWN)){
        vng_entity untouched={9,8,7};
        vng_query_v2 nested={0};
        unsigned char one[4]={0};
        const vng_ecsdb_api_v2 *v2=vng_ecsdb_api_as_v2(api);
        if(api->draft_reset(api->context)!=VNG_BAD_STATE||
           api->draft_spawn(api->context,&untouched)!=VNG_BAD_STATE||untouched.session!=9||
           api->entity_despawn(api->context,entities[0])!=VNG_BAD_STATE||
           api->entity_property(api->context,entities[0],p->score,"value","99")!=VNG_BAD_STATE||
           v2->query(api->context,&nested,visit,user)!=VNG_BAD_STATE)return VNG_INVALID;
        if(p->foreign.session&&api->entity_read(api->context,p->foreign,p->score,one,4)!=VNG_STALE)return VNG_INVALID;
        p->guard_checks++;
    }
    if(p->mode==QUERY_VISITOR_STOP)return VNG_QUERY_STOP;
    if(p->mode==QUERY_VISITOR_FAIL)return VNG_INVALID;
    return VNG_OK;
}
static vng_status tick(void *user,const vng_ecsdb_api_v1 *api,uint64_t delta){
    QueryProbe *p=(QueryProbe *)user;
    if(!delta)return VNG_INVALID;
    p->ticks++;
    p->visited=p->batches=p->guard_checks=0;p->sum=0;
    for(uint32_t i=0;i<p->entity_limit;++i)p->expected[i].seen=0;
    const vng_ecsdb_api_v2 *v2=vng_ecsdb_api_as_v2(api);
    if(!v2)return VNG_INVALID;
    /* Bounded caller scratch, no per-entity allocations. */
    vng_entity entities[128];
    unsigned char wire[128*4];
    if(!p->capacity||p->capacity>128)return VNG_INVALID;
    uint32_t required[2]={p->tag,p->score};
    uint32_t excluded[2]={p->hidden,p->blocked};
    vng_query_v2 q={required,2,excluded,2,p->score,p->capacity,entities,wire,(uint64_t)p->capacity*4};
    if(p->mode==QUERY_SPARSE){required[0]=p->mark;q.required_count=1;q.excluded_count=0;q.projection=p->mark;}
    else if(p->mode==QUERY_MIXED_SPARSE){required[0]=p->mark;required[1]=p->score;q.excluded_count=0;q.projection=p->mark;}
    else if(p->mode==QUERY_TAG){q.required_count=1;q.excluded_count=0;q.projection=p->tag;q.wire=0;q.wire_capacity=0;}
    else if(p->mode==QUERY_ALL){q.required_count=0;q.excluded_count=0;q.projection=VNG_ECSDB_NO_PROJECTION;q.wire=0;q.wire_capacity=0;}
    else if(p->mode==QUERY_UNBATCHED||p->mode==QUERY_VISITOR_STOP||p->mode==QUERY_VISITOR_FAIL){
        q.projection=VNG_ECSDB_NO_PROJECTION;q.wire=0;q.wire_capacity=0;
    }
    if(p->profile){q.excluded_count=0;if(p->profile==1){required[0]=p->score;q.required_count=1;}}
    if(p->mode==QUERY_BAD_ARGUMENTS){
        vng_query_v2 bad=q;bad.capacity=0;
        if(v2->query(api->context,&bad,visit,user)!=VNG_INVALID)return VNG_INVALID;
        bad=q;bad.wire_capacity=3;
        if(v2->query(api->context,&bad,visit,user)!=VNG_INVALID)return VNG_INVALID;
        bad=q;bad.wire=entities;
        if(v2->query(api->context,&bad,visit,user)!=VNG_INVALID)return VNG_INVALID;
        bad=q;bad.projection=p->mark;
        if(v2->query(api->context,&bad,visit,user)!=VNG_INVALID)return VNG_INVALID;
        bad=q;bad.required=0;
        if(v2->query(api->context,&bad,visit,user)!=VNG_INVALID)return VNG_INVALID;
        bad=q;required[0]=required[1];
        if(v2->query(api->context,&bad,visit,user)!=VNG_INVALID)return VNG_INVALID;
        required[0]=p->tag;bad=q;excluded[0]=p->score;
        if(v2->query(api->context,&bad,visit,user)!=VNG_INVALID)return VNG_INVALID;
        excluded[0]=p->hidden;bad=q;required[0]=UINT32_MAX;
        if(v2->query(api->context,&bad,visit,user)!=VNG_INVALID||p->batches||p->visited)return VNG_INVALID;
        return VNG_OK;
    }
    const vng_status result=v2->query(api->context,&q,visit,user);
    if(p->mode==QUERY_ENCODE_FAIL){
        return result==VNG_INVALID&&!p->visited?VNG_OK:VNG_INVALID;
    }
    if(p->mode==QUERY_VISITOR_STOP||p->mode==QUERY_VISITOR_FAIL){
        if(p->batches!=1||result!=(p->mode==QUERY_VISITOR_STOP?VNG_QUERY_STOP:VNG_BACKEND_ERROR))return VNG_INVALID;
        /* Read scope must be released even on early return/failure. */
        return (api->capabilities&VNG_ECSDB_COMPOSE)&&api->draft_reset(api->context)!=VNG_OK?VNG_INVALID:VNG_OK;
    }
    if(result!=VNG_OK||p->visited!=p->expected_count)return VNG_INVALID;
    for(uint32_t i=0;i<p->entity_limit;++i)if(p->expected[i].seen!=p->expected[i].selected)return VNG_INVALID;
    return VNG_OK;
}
static void detach(void *user,const vng_ecsdb_api_v1 *api){(void)api;((QueryProbe *)user)->detached++;}
vng_native_module_v1 query_fixture_module(void){
    const vng_native_module_v1 m={VNG_ECSDB_ABI_V2,sizeof(vng_native_module_v1),VNG_ECSDB_READ|VNG_ECSDB_QUERY,attach,tick,detach};return m;
}
#ifdef VEINGINE_QUERY_PLUGIN
static vng_status create(const void *config,uint64_t bytes,void **state){
    if(!config||bytes!=sizeof(QueryProbe *)||!state)return VNG_INVALID;
    QueryProbe *p=0;memcpy(&p,config,sizeof(p));if(!p)return VNG_INVALID;
    p->created++;*state=p;return VNG_OK;
}
static void destroy(void *state){((QueryProbe *)state)->destroyed++;}
VNG_NATIVE_PLUGIN_EXPORT const vng_native_plugin_v1 *veingine_native_plugin_v1(void){
    static const vng_native_plugin_v1 plugin={VNG_NATIVE_PLUGIN_ABI_V1,sizeof(vng_native_plugin_v1),
        {VNG_ECSDB_ABI_V2,sizeof(vng_native_module_v1),VNG_ECSDB_READ|VNG_ECSDB_QUERY,attach,tick,detach},create,destroy};
    return &plugin;
}
#endif
