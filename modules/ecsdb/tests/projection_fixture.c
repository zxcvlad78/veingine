#include "projection_fixture.h"
#include "veingine/ecsdb/native_plugin.h"
#include <stddef.h>
#include <string.h>

/* This C11 consumer verifies the exact portable fixture schema declared by
 * the host, never casts row bytes to a native component. */
enum { RICH_BYTES=69, MARK_BYTES=4, FULL_ROW=RICH_BYTES+MARK_BYTES, SELECTED_ROW=MARK_BYTES+8+4+32+1+8,
    BENCH_ROW=MARK_BYTES+4, BATCH=128 };
static uint64_t scalar(const unsigned char *p,uint32_t n){
    uint64_t bits=0;for(uint32_t i=0;i<n;++i)bits|=(uint64_t)p[i]<<(8*i);return bits;
}
static uint32_t component(const vng_ecsdb_api_v1 *api,const char *name,uint64_t size,uint32_t *id){
    uint64_t bytes=0;
    return api->component_find(api->context,name,id,&bytes)==VNG_OK&&bytes==size;
}
static uint32_t field(const vng_ecsdb_api_v3 *v3,uint32_t component_id,const char *name,
    uint32_t ordinal,uint64_t size,uint32_t *out){
    uint64_t bytes=0;
    return v3->field_find(v3->base.base.context,component_id,name,out,&bytes)==VNG_OK&&bytes==size&&*out==ordinal;
}
static vng_status attach(void *user,const vng_ecsdb_api_v1 *api){
    ProjectionProbe *p=(ProjectionProbe *)user;const vng_ecsdb_api_v3 *v3=vng_ecsdb_api_as_v3(api);
    if(!v3||vng_ecsdb_api_as_v2(api)||!v3->base.query||!v3->query_projected||!v3->field_find)return VNG_INVALID;
    p->api=api;++p->attached;
    uint32_t missing=123;uint64_t unchanged=456;
    if(!component(api,"mark",MARK_BYTES,&p->mark)||!component(api,"rich",RICH_BYTES,&p->rich)||
       !component(api,"tag",0,&p->tag)||!component(api,"blocked",0,&p->blocked)||
       !field(v3,p->rich,"exact",0,8,&p->exact)||!field(v3,p->rich,"value",1,4,&p->value)||
       !field(v3,p->rich,"label",3,32,&p->label)||!field(v3,p->rich,"flag",4,1,&p->flag)||
       !field(v3,p->rich,"signed64",5,8,&p->signed64)||
       v3->field_find(api->context,p->rich,"hidden",&missing,&unchanged)!=VNG_NOT_FOUND||
       missing!=123||unchanged!=456||v3->field_find(api->context,UINT32_MAX,"value",&missing,&unchanged)!=VNG_INVALID||
       missing!=123||unchanged!=456)return VNG_INVALID;
    return VNG_OK;
}
typedef struct Visit {
    ProjectionProbe *probe;
    uint32_t *fields,*required;
    vng_query_projection_v3 *columns;
} Visit;
static vng_status visit(void *opaque,const vng_entity *entities,const void *wire,uint32_t count,uint64_t row_bytes){
    Visit *v=(Visit *)opaque;ProjectionProbe *p=v->probe;const vng_ecsdb_api_v1 *api=p->api;
    const vng_ecsdb_api_v3 *v3=vng_ecsdb_api_as_v3(api);
    const int full=p->mode==PROJECT_FULL||p->mode==PROJECT_BENCH_FULL;
    const int bench=p->mode==PROJECT_BENCH_FULL||p->mode==PROJECT_BENCH_SELECTED;
    const uint64_t expected_bytes=(p->mode==PROJECT_IDENTITIES||p->mode==PROJECT_PREFIX)?0:full?FULL_ROW:bench?BENCH_ROW:SELECTED_ROW;
    if(!count||count>p->capacity||!entities||row_bytes!=expected_bytes||((wire!=0)!=(row_bytes!=0)))return VNG_INVALID;
    ++p->batches;
    for(uint32_t i=0;i<count;++i){
        const vng_entity e=entities[i];
        if(!e.session||e.index>=p->entity_limit||!e.generation)return VNG_INVALID;
        if(!p->session)p->session=e.session;
        ProjectionExpected *ex=p->expected+e.index;
        if(e.session!=p->session||!ex->enabled||ex->seen||e.generation!=ex->generation)return VNG_INVALID;
        ex->seen=1;++p->visited;
        if(row_bytes){
            const unsigned char *row=(const unsigned char *)wire+(size_t)i*row_bytes;
            if(scalar(row,4)!=ex->mark)return VNG_INVALID;
            const size_t value_offset=full||!bench?MARK_BYTES+8:MARK_BYTES;
            if(scalar(row+value_offset,4)!=ex->value)return VNG_INVALID;
            if(!bench){
                if(scalar(row+MARK_BYTES,8)!=UINT64_MAX)return VNG_INVALID;
                if(full){
                    unsigned char reference[RICH_BYTES];
                    if(api->entity_read(api->context,e,p->rich,reference,RICH_BYTES)!=VNG_OK||
                       memcmp(reference,row+MARK_BYTES,RICH_BYTES))return VNG_INVALID;
                }else{
                    const unsigned char *text=row+MARK_BYTES+8+4;
                    if(memcmp(text,"forge",6)||text[31]!=0||text[32]!=1||
                       scalar(text+33,8)!=(UINT64_C(1)<<63))return VNG_INVALID;
                    if(p->mode!=PROJECT_SELECTED_INVALID){
                        unsigned char reference[RICH_BYTES];
                        if(api->entity_read(api->context,e,p->rich,reference,RICH_BYTES)!=VNG_OK||
                           memcmp(reference,row+MARK_BYTES,12)||memcmp(reference+16,text,41))return VNG_INVALID;
                    }
                }
            }
        }
        p->sum+=(uint64_t)ex->value+ex->mark;
    }
    if(!bench&&p->mode!=PROJECT_IDENTITIES&&p->mode!=PROJECT_PREFIX){
        vng_query_v3 nested={0};
        if(v3->query_projected(api->context,&nested,visit,v)!=VNG_BAD_STATE||
           api->entity_property(api->context,entities[0],p->rich,"value","99")!=VNG_BAD_STATE||
           api->entity_despawn(api->context,entities[0])!=VNG_BAD_STATE)return VNG_INVALID;
        ++p->guards;
    }
    if(p->mode==PROJECT_COPY_INPUTS&&p->batches==1){
        // Caller data is copied before traversal. Overwrite it to ensure
        // later batches use the admitted plan, not caller aliases.
        v->fields[0]=UINT32_MAX;v->required[0]=UINT32_MAX;v->columns[0].component=UINT32_MAX;
    }
    if(p->mode==PROJECT_STOP)return VNG_QUERY_STOP;
    if(p->mode==PROJECT_FAIL)return VNG_INVALID;
    return VNG_OK;
}
static vng_status tick(void *user,const vng_ecsdb_api_v1 *api,uint64_t delta){
    ProjectionProbe *p=(ProjectionProbe *)user;
    const vng_ecsdb_api_v3 *v3=vng_ecsdb_api_as_v3(api);
    if(!delta||!v3||!p->capacity||p->capacity>BATCH)return VNG_INVALID;
    p->batches=p->visited=p->guards=0;p->sum=0;
    for(uint32_t i=0;i<p->entity_limit;++i)p->expected[i].seen=0;
    uint32_t required[3]={p->tag,p->rich,p->mark};
    const uint32_t excluded[1]={p->blocked};
    uint32_t fields[5]={p->exact,p->value,p->label,p->flag,p->signed64};
    vng_query_projection_v3 columns[3]={{p->mark,0,0},{p->rich,fields,5},{p->tag,0,0}};
    vng_entity entities[BATCH];
    unsigned char wire[BATCH*FULL_ROW+2];
    memset(wire,0xa5,sizeof(wire));
    size_t row=SELECTED_ROW;
    if(p->mode==PROJECT_FULL||p->mode==PROJECT_FULL_INVALID||p->mode==PROJECT_BENCH_FULL){
        columns[1].fields=0;columns[1].field_count=0;row=FULL_ROW;
    }else if(p->mode==PROJECT_BENCH_SELECTED){
        fields[0]=p->value;columns[1].field_count=1;row=BENCH_ROW;
    }
    vng_query_v3 q={required,3,excluded,1,columns,3,p->capacity,entities,wire+1,(uint64_t)p->capacity*row};
    Visit v={p,fields,required,columns};
    if(p->mode==PROJECT_PREFIX){
        const vng_query_v2 old={required,3,excluded,1,VNG_ECSDB_NO_PROJECTION,p->capacity,entities,0,0};
        return v3->base.query(api->context,&old,visit,&v);
    }
    if(p->mode==PROJECT_IDENTITIES){q.projections=0;q.projection_count=0;q.wire=0;q.wire_capacity=0;}
    if(p->mode==PROJECT_NO_GRANT)
        return v3->query_projected(api->context,&q,visit,&v)==VNG_DENIED?VNG_OK:VNG_INVALID;
    if(p->mode==PROJECT_BAD){
        vng_query_v3 bad=q;bad.capacity=0;
        if(v3->query_projected(api->context,&bad,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        bad=q;bad.wire_capacity=1;
        if(v3->query_projected(api->context,&bad,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        bad=q;bad.wire=entities;
        if(v3->query_projected(api->context,&bad,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        bad=q;bad.projection_count=4;
        if(v3->query_projected(api->context,&bad,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        bad=q;bad.projections=0;
        if(v3->query_projected(api->context,&bad,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        columns[0].component=p->rich;
        if(v3->query_projected(api->context,&q,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        columns[0].component=p->mark;columns[1].component=p->blocked;
        if(v3->query_projected(api->context,&q,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        columns[1].component=p->rich;required[1]=p->blocked;
        if(v3->query_projected(api->context,&q,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        required[1]=p->rich;
        bad=q;bad.projections=columns+2;bad.projection_count=1;
        if(v3->query_projected(api->context,&bad,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        fields[1]=fields[0];
        if(v3->query_projected(api->context,&q,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        fields[1]=UINT32_MAX;
        if(v3->query_projected(api->context,&q,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        fields[1]=p->value;columns[1].field_count=0;
        if(v3->query_projected(api->context,&q,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        columns[1].field_count=5;columns[1].fields=0;
        if(v3->query_projected(api->context,&q,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        columns[1].fields=fields;columns[1].field_count=UINT32_MAX;
        if(v3->query_projected(api->context,&q,visit,&v)!=VNG_INVALID)return VNG_INVALID;
        return !p->batches&&!p->visited?VNG_OK:VNG_INVALID;
    }
    const vng_status result=v3->query_projected(api->context,&q,visit,&v);
    if(wire[0]!=0xa5||wire[1+(size_t)p->capacity*row]!=0xa5)return VNG_INVALID;
    if(p->mode==PROJECT_FULL_INVALID)return result==VNG_INVALID&&!p->batches?VNG_OK:VNG_INVALID;
    if(p->mode==PROJECT_STOP||p->mode==PROJECT_FAIL)
        return p->batches==1&&result==(p->mode==PROJECT_STOP?VNG_QUERY_STOP:VNG_BACKEND_ERROR)?VNG_OK:VNG_INVALID;
    return result;
}
static void detach(void *user,const vng_ecsdb_api_v1 *api){(void)api;++((ProjectionProbe *)user)->detached;}
vng_native_module_v1 projection_fixture_module(void){
    const vng_native_module_v1 m={VNG_ECSDB_ABI_V3,sizeof(m),VNG_ECSDB_READ|VNG_ECSDB_QUERY|VNG_ECSDB_PROJECT,attach,tick,detach};
    return m;
}
#ifdef VEINGINE_PROJECTION_PLUGIN
static vng_status create(const void *config,uint64_t size,void **state){
    if(!config||size!=sizeof(ProjectionProbe *)||!state)return VNG_INVALID;
    ProjectionProbe *p=0;memcpy(&p,config,sizeof(p));if(!p)return VNG_INVALID;
    ++p->created;*state=p;return VNG_OK;
}
static void destroy(void *user){++((ProjectionProbe *)user)->destroyed;}
VNG_NATIVE_PLUGIN_EXPORT const vng_native_plugin_v1 *veingine_native_plugin_v1(void);
const vng_native_plugin_v1 *veingine_native_plugin_v1(void){
    static const vng_native_plugin_v1 plugin={VNG_NATIVE_PLUGIN_ABI_V1,sizeof(plugin),
        {VNG_ECSDB_ABI_V3,sizeof(vng_native_module_v1),VNG_ECSDB_READ|VNG_ECSDB_QUERY|VNG_ECSDB_PROJECT,attach,tick,detach},
        create,destroy};
    return &plugin;
}
#endif
