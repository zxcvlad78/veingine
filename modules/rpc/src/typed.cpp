#include "veingine/rpc/typed.hpp"
#include "veingine/memory/aligned.hpp"
#include "rpc_internal.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::rpc {
namespace {
constexpr size_t signature_size=8;
struct MethodEntry {const MethodSchema *method;const schema::RegistryEntry *request,*response;uint64_t signature;};
bool key_valid(const char *s){if(!s||!*s)return false;for(;*s;++s)if(!((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||(*s>='0'&&*s<='9')||*s=='_'||*s=='-'||*s=='.'))return false;return true;}
int compare(const void *a,const void *b){return strcmp(static_cast<const MethodEntry *>(a)->method->key,static_cast<const MethodEntry *>(b)->method->key);}
int compare_schema(const void *a,const void *b){return strcmp((*static_cast<const schema::Schema *const *>(a))->key,(*static_cast<const schema::Schema *const *>(b))->key);}
void put(uint8_t *p,uint64_t n){for(size_t i=0;i<signature_size;++i)p[i]=uint8_t(n>>(8*i));}
uint64_t get(const uint8_t *p){uint64_t n=0;for(size_t i=0;i<signature_size;++i)n|=uint64_t(p[i])<<(8*i);return n;}
uint64_t method_signature(const MethodSchema &m){
    // Method key and direction distinguish schemas with identical fields.
    uint64_t h=UINT64_C(14695981039346656037);auto byte=[&](uint8_t v){h=(h^v)*UINT64_C(1099511628211);};
    for(const char *p=m.key;*p;++p)byte(uint8_t(*p));
    byte(0);byte(uint8_t(m.direction));
    h=schema::schema_set_signature_add(h,*m.request);return schema::schema_set_signature_add(h,*m.response);
}
bool allowed(Direction d,bool from_server){return (uint8_t(d)&uint8_t(from_server?Direction::server_to_client:Direction::client_to_server))!=0;}
net::NetResult invalid(){return {net::net_invalid,0,0};}
}
struct TypedMethods {schema::Registry *registry;MethodEntry *entries;RpcMethodId *ids;uint32_t count;uint8_t *wire,*native;size_t max_wire,max_native;TypedAuthorization policy;bool authorizing;};
namespace {
const MethodEntry *find(const TypedMethods *r,const char *key){if(!r||!key)return nullptr;uint32_t lo=0,hi=r->count;while(lo<hi){const uint32_t m=lo+(hi-lo)/2;if(strcmp(r->entries[m].method->key,key)<0)lo=m+1;else hi=m;}return lo<r->count&&!strcmp(r->entries[lo].method->key,key)?r->entries+lo:nullptr;}
const MethodEntry *find(const TypedMethods *r,RpcMethodId id){return r&&id.value&&id.value<=r->count?r->entries+id.value-1:nullptr;}
bool bound(const TypedMethods *r,const Rpc *rpc){return r&&!r->authorizing&&rpc&&!rpc->authorizing&&rpc->config.methods==r->ids&&rpc->config.method_count==r->count&&rpc->config.max_payload>=r->max_wire&&(rpc->server||rpc->client);}
bool encode(TypedMethods *r,const MethodEntry &m,const schema::RegistryEntry &e,const void *value,size_t *written){
    if((e.binding.schema->storage.size&&!value)||(!e.binding.schema->storage.size&&value)||e.wire_size>r->max_wire-signature_size||!schema::registry_wire_encode(e,value,r->wire+signature_size,e.wire_size))return false;
    put(r->wire,m.signature);*written=signature_size+e.wire_size;return true;
}
bool decode(TypedMethods *r,const MethodEntry &m,const schema::RegistryEntry &e,const RpcEvent &event){
    if(!event.data||event.size<signature_size||event.size-signature_size!=e.wire_size||get(event.data)!=m.signature)return false;
    const auto &s=*e.binding.schema;const auto n=s.storage.size;
    if(n){if(s.initial)memcpy(r->native,s.initial,n);else memset(r->native,0,n);}
    return schema::registry_wire_decode(e,event.data+signature_size,e.wire_size,r->native)&&schema::schema_value_valid(s,n?r->native:nullptr);
}
}
TypedMethods *typed_methods_create(const MethodSchema *methods,uint32_t count,size_t max_wire,size_t max_native,TypedAuthorization policy){
    if(!methods||!count||count>UINT32_MAX/2||size_t(count)>SIZE_MAX/sizeof(MethodEntry)||size_t(count)*2>SIZE_MAX/sizeof(const schema::Schema *)||size_t(count)>SIZE_MAX/sizeof(RpcMethodId)||max_wire<signature_size)return nullptr;
    auto *r=static_cast<TypedMethods *>(calloc(1,sizeof(TypedMethods)));if(!r)return nullptr;r->count=count;r->policy=policy;
    r->entries=static_cast<MethodEntry *>(calloc(count,sizeof(MethodEntry)));r->ids=static_cast<RpcMethodId *>(malloc(size_t(count)*sizeof(RpcMethodId)));
    auto **schemas=static_cast<const schema::Schema **>(malloc(size_t(count)*2*sizeof(schema::Schema *)));
    if(!r->entries||!r->ids||!schemas){free(schemas);typed_methods_destroy(r);return nullptr;}
    bool ok=true;
    for(uint32_t i=0;i<count;++i){const auto &m=methods[i];if(!key_valid(m.key)||!m.request||!m.response||!m.request->key||!m.response->key||uint8_t(m.direction)<1||uint8_t(m.direction)>3){ok=false;break;}
        r->entries[i].method=&m;schemas[2*i]=m.request;schemas[2*i+1]=m.response;}
    uint32_t unique=0;
    if(ok){qsort(schemas,size_t(count)*2,sizeof(*schemas),compare_schema);
        for(uint32_t i=0;i<count*2;++i){if(unique&&!strcmp(schemas[unique-1]->key,schemas[i]->key)){if(schemas[unique-1]!=schemas[i]){ok=false;break;}}else schemas[unique++]=schemas[i];}}
    if(ok)r->registry=schema::registry_catalog(schemas,unique,SIZE_MAX);
    free(schemas);
    if(!r->registry){typed_methods_destroy(r);return nullptr;}
    qsort(r->entries,count,sizeof(MethodEntry),compare);
    size_t alignment=sizeof(void *);r->max_wire=signature_size;
    for(uint32_t i=0;i<count;++i){auto &e=r->entries[i];const auto &m=*e.method;
        if(i&&!strcmp(m.key,r->entries[i-1].method->key)){typed_methods_destroy(r);return nullptr;}
        e.request=schema::registry_find(r->registry,m.request->key);e.response=schema::registry_find(r->registry,m.response->key);e.signature=method_signature(m);r->ids[i]={i+1};
        const schema::RegistryEntry *entries[]{e.request,e.response};for(const auto *entry:entries){if(!entry||entry->wire_size>max_wire-signature_size||entry->binding.schema->storage.size>max_native){typed_methods_destroy(r);return nullptr;}
            if(signature_size+entry->wire_size>r->max_wire)r->max_wire=signature_size+entry->wire_size;
            const auto &d=entry->binding.schema->storage;if(d.size>r->max_native)r->max_native=d.size;if(d.alignment>alignment)alignment=d.alignment;}}
    r->wire=static_cast<uint8_t *>(malloc(r->max_wire));
    if(r->wire)r->native=static_cast<uint8_t *>(memory::allocate_aligned(r->max_native?r->max_native:1,alignment));
    if(!r->wire||!r->native){typed_methods_destroy(r);return nullptr;}return r;
}
void typed_methods_destroy(TypedMethods *r){if(r&&!r->authorizing){schema::registry_destroy(r->registry);free(r->entries);free(r->ids);free(r->wire);memory::free_aligned(r->native);free(r);}}
bool typed_methods_config(const TypedMethods *r,RpcConfig *c){if(!r||r->authorizing||!c||c->max_payload<r->max_wire)return false;c->methods=r->ids;c->method_count=r->count;return true;}
size_t typed_methods_wire_bytes(const TypedMethods *r){return r?r->max_wire:0;}
void typed_clear_sensitive(TypedMethods *r,Rpc *rpc){
    if((r&&r->authorizing)||(rpc&&rpc->authorizing))return;
    if(r){net::net_secure_clear(r->wire,r->max_wire);net::net_secure_clear(r->native,r->max_native);}
    rpc_clear_scratch(rpc);
}
net::NetResult typed_call(TypedMethods *r,Rpc *rpc,session::NetPeerId peer,const char *key,const void *request,uint64_t now,uint64_t timeout,RpcCallId *call){
    if(!bound(r,rpc))return invalid();
    const auto *m=find(r,key);size_t n{};
    if(!m||!allowed(m->method->direction,rpc->server!=nullptr)||!encode(r,*m,*m->request,request,&n))return invalid();
    return rpc_call(rpc,peer,{uint32_t(m-r->entries)+1},r->wire,n,now,timeout,call);
}
namespace {
bool authorize(TypedMethods *r,Rpc *rpc,session::NetPeerId peer,const MethodSchema &m,const void *value){
    if(!r->policy.authorize)return m.access==0;
    r->authorizing=rpc->authorizing=true;
    bool ok=false;
    try{ok=r->policy.authorize(r->policy.user,peer,m,value);}
    catch(...){ok=false;}
    r->authorizing=rpc->authorizing=false;
    return ok;
}
void reject(Rpc *rpc,RpcEvent &ev,RpcEventKind kind,bool request){
    if(request){ev.status=rpc_application_error;ev.transport=detail::rpc_reject_typed(rpc,ev.peer,ev.call,ev.method);}
    ev.kind=kind;ev.data=nullptr;ev.size=0;
}
}
net::NetResult typed_poll(TypedMethods *r,Rpc *rpc,uint64_t now,TypedEvent *out){
    if(!out||(r&&r->authorizing)||(rpc&&rpc->authorizing))return invalid();
    *out={};if(!bound(r,rpc))return invalid();
    auto result=rpc_poll(rpc,now,&out->transport);if(result.status!=net::net_ok)return result;
    auto &ev=out->transport;const bool request=ev.kind==rpc_request,response=ev.kind==rpc_response;
    if(!request&&!response)return result;
    const auto *m=find(r,ev.method);
    if(!m){reject(rpc,ev,rpc_invalid_wire,request);return result;}
    out->method=m->method;
    if(!allowed(m->method->direction,request?rpc->client!=nullptr:rpc->server!=nullptr)){
        reject(rpc,ev,rpc_invalid_wire,request);return result;
    }
    if(response&&ev.status!=rpc_success){
        if(ev.size)reject(rpc,ev,rpc_invalid_wire,false);
        else{out->valid=true;ev.data=nullptr;}
        return result;
    }
    const auto &entry=*(request?m->request:m->response);
    if(!decode(r,*m,entry,ev)){reject(rpc,ev,rpc_invalid_wire,request);return result;}
    const void *value=entry.binding.schema->storage.size?r->native:nullptr;
    if(request){
        if(!authorize(r,rpc,ev.peer,*m->method,value)){
            reject(rpc,ev,rpc_denied,true);return result;
        }
        if(!detail::rpc_admit_typed(rpc,ev.peer,ev.call,ev.method)){
            reject(rpc,ev,rpc_invalid_wire,true);return result;
        }
    }
    out->valid=true;out->value=value;out->endpoint=request?rpc:nullptr;return result;
}
net::NetResult typed_reply(TypedMethods *r,Rpc *rpc,const TypedEvent &event,RpcStatus status,const void *response){
    if(!bound(r,rpc)||!event.valid||event.endpoint!=rpc||event.transport.kind!=rpc_request)return invalid();
    const auto *m=find(r,event.transport.method);if(!m||event.method!=m->method||!allowed(m->method->direction,rpc->client!=nullptr))return invalid();
    if(status!=rpc_success){if(response)return invalid();return detail::rpc_reply_typed(rpc,event.transport.peer,event.transport.call,event.transport.method,status,nullptr,0);}
    size_t n{};if(!encode(r,*m,*m->response,response,&n))return invalid();
    return detail::rpc_reply_typed(rpc,event.transport.peer,event.transport.call,event.transport.method,status,r->wire,n);
}
} // namespace veingine::rpc
