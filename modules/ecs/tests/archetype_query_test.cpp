#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/access.hpp"
#include <stdio.h>
#include <stdlib.h>

namespace {
using namespace veingine::ecs;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"archetype query:%d: %s\n",__LINE__,#x);exit(1);} } while(0)
constexpr uint32_t table_count=96,rows_per_table=16,dense_count=128,sparse_count=8;
constexpr uint32_t entity_count=(table_count+1)*rows_per_table;
constexpr uint32_t component_count=1+dense_count+sparse_count+table_count;
struct Fixture {
    EcsWorld *world;
    EcsComponent value,dense[dense_count],sparse[sparse_count],unique[table_count];
    EcsEntity rows[entity_count];
    uint32_t inverse[entity_count];
};
bool dense_has(uint32_t table,uint32_t tag){
    if(table>=table_count)return false;
    if(tag<64)return !(table%4==0&&tag==15)&&!(table%4==1&&tag==47);
    const uint32_t group=64+(table%8)*4;
    return tag>=group&&tag<group+4;
}
bool sparse_has(uint32_t table,uint32_t row,uint32_t tag){
    const auto sample=table*rows_per_table+row;
    return tag<4?sample%(tag+2)!=0:sample%(tag+1)==0;
}
EcsComponent reg(Fixture &f,size_t size,EcsStorage storage){
    EcsComponent c{};
    CHECK(ecs_register(f.world,{size,size?alignof(uint32_t):1,storage},&c)==ECS_OK);
    return c;
}
void create(Fixture &f){
    f.world=ecs_create({entity_count,component_count,table_count+3});CHECK(f.world);
    f.value=reg(f,sizeof(uint32_t),ECS_ARCHETYPE);
    // Interleaved registration proves that missing sparse IDs are ignored by
    // table membership, not inferred from a contiguous ID range.
    for(uint32_t i=0;i<dense_count;++i){
        f.dense[i]=reg(f,0,ECS_ARCHETYPE);
        if(i%16==0)f.sparse[i/16]=reg(f,0,ECS_SPARSE);
    }
    for(auto &id:f.unique)id=reg(f,0,ECS_ARCHETYPE);
    for(uint32_t t=0;t<table_count;++t){
        EcsComponent ids[dense_count+2]{f.value};
        const void *values[dense_count+2]{&t};
        uint32_t n=1;
        for(uint32_t i=0;i<dense_count;++i)if(dense_has(t,i))ids[n++]=f.dense[i];
        ids[n++]=f.unique[t];
        CHECK(ecs_spawn_many_values(f.world,{ids,n},values,rows_per_table,f.rows+t*rows_per_table)==ECS_OK);
    }
    // Actual empty archetype contains sparse-tag-only entities.
    CHECK(ecs_spawn_many(f.world,{nullptr,0},rows_per_table,f.rows+table_count*rows_per_table)==ECS_OK);
    for(uint32_t row=0;row<rows_per_table;++row)for(uint32_t t=0;t<=table_count;++t){
        const auto e=f.rows[t*rows_per_table+row];CHECK(e.index<entity_count);
        f.inverse[e.index]=t*rows_per_table+row;
        for(uint32_t i=0;i<sparse_count;++i)if(sparse_has(t,row,i))CHECK(ecs_add(f.world,e,f.sparse[i],nullptr)==ECS_OK);
    }
    CHECK(ecs_stats(f.world).entities==entity_count&&ecs_stats(f.world).archetypes==table_count+1);
}
bool has(const Fixture &f,uint32_t table,uint32_t row,EcsComponent id){
    if(id==f.value)return table<table_count;
    for(uint32_t i=0;i<dense_count;++i)if(id==f.dense[i])return dense_has(table,i);
    for(uint32_t i=0;i<sparse_count;++i)if(id==f.sparse[i])return sparse_has(table,row,i);
    for(uint32_t i=0;i<table_count;++i)if(id==f.unique[i])return i==table;
    return false;
}
struct Query {EcsComponent required[component_count],excluded[component_count];uint32_t nr,ne;};
void insert(EcsComponent *ids,uint32_t &count,EcsComponent id){
    // Sorted, unique test declarations, independent of production search.
    uint32_t at=count;
    while(at&&ids[at-1]>id){ids[at]=ids[at-1];--at;}
    CHECK(!at||ids[at-1]!=id);ids[at]=id;++count;
}
Query query(const Fixture &f,uint32_t kind){
    Query q{};
    auto req=[&](EcsComponent id){insert(q.required,q.nr,id);};
    auto exc=[&](EcsComponent id){insert(q.excluded,q.ne,id);};
    if(kind!=5&&kind!=6&&kind!=10&&kind!=11&&kind!=12)req(f.value);
    switch(kind){
    case 0:break;
    case 1:req(f.dense[0]);req(f.dense[1]);break;
    case 2:for(uint32_t i=0;i<64;++i)req(f.dense[i]);for(uint32_t i=80;i<112;++i)exc(f.dense[i]);break;
    case 3:for(uint32_t i=0;i<64;i+=4)req(f.dense[i]);for(uint32_t i=96;i<128;++i)exc(f.dense[i]);break;
    case 4:
        for(uint32_t i=0;i<32;++i)req(f.dense[i]);
        for(uint32_t i=0;i<4;++i)req(f.sparse[i]);
        for(uint32_t i=4;i<8;++i)exc(f.sparse[i]);
        for(uint32_t i=96;i<112;++i)exc(f.dense[i]);
        break;
    case 5:req(f.sparse[0]);break;
    case 6:for(uint32_t i=64;i<112;++i)exc(f.dense[i]);exc(f.sparse[7]);break;
    case 7:req(f.dense[93]);req(f.dense[127]);break;
    case 8:
        for(uint32_t i=0;i<64;i+=2)req(f.dense[i]);
        req(f.sparse[3]);for(uint32_t i=4;i<8;++i)exc(f.sparse[i]);break;
    case 9:
        req(f.dense[17]);for(uint32_t i=0;i<8;++i)exc(f.dense[96+i]);break;
    case 10:break; // empty required/excluded includes the actual empty table first
    case 11:for(uint32_t i=0;i<4;++i)req(f.sparse[i]);for(uint32_t i=4;i<8;++i)exc(f.sparse[i]);break;
    case 12:req(f.sparse[0]);for(uint32_t i=4;i<8;++i)exc(f.sparse[i]);break;
    default:CHECK(false);
    }
    return q;
}
bool wanted(const Fixture &f,const Query &q,uint32_t row){
    const uint32_t t=row/rows_per_table,r=row%rows_per_table;
    for(uint32_t i=0;i<q.nr;++i)if(!has(f,t,r,q.required[i]))return false;
    for(uint32_t i=0;i<q.ne;++i)if(has(f,t,r,q.excluded[i]))return false;
    return true;
}
void verify(const Fixture &f,const Query &q){
    bool seen[entity_count]{};
    bool sparse_required=false,has_value=false;
    for(uint32_t i=0;i<q.nr;++i){
        if(q.required[i]==f.value)has_value=true;
        for(auto id:f.sparse)if(id==q.required[i])sparse_required=true;
    }
    EcsQuery cursor{};EcsBatch batch{};
    CHECK(ecs_query_begin(f.world,{q.required,q.nr},{q.excluded,q.ne},&cursor)==ECS_OK);
    uint32_t count=0,last=0;
    EcsStatus status{};
    while((status=ecs_query_next(&cursor,&batch))==ECS_OK){
        const uint32_t *values=nullptr;
        if(has_value){size_t stride{};values=static_cast<const uint32_t *>(ecs_batch_column_const(&batch,f.value,&stride));CHECK(values&&stride==sizeof(uint32_t));}
        if(sparse_required&&q.nr>1)CHECK(batch.count==1);
        for(uint32_t i=0;i<batch.count;++i){
            const auto e=batch.entities[i];CHECK(e.index<entity_count);
            const uint32_t row=f.inverse[e.index];
            CHECK(f.rows[row]==e&&!seen[row]&&wanted(f,q,row));
            // The empty archetype precedes the tables created afterward,
            // even though its entities were spawned last in this fixture.
            const uint32_t rank=row>=table_count*rows_per_table?row-table_count*rows_per_table:row+rows_per_table;
            if(!sparse_required&&count)CHECK(rank>last);
            if(values)CHECK(values[i]==row/rows_per_table);
            last=rank;seen[row]=true;++count;
        }
    }
    CHECK(status==ECS_END&&!batch.count);
    uint32_t expected=0;
    for(uint32_t row=0;row<entity_count;++row){const bool yes=wanted(f,q,row);CHECK(seen[row]==yes);expected+=yes;}
    CHECK(count==expected);
}
void lifetime(Fixture &f){
    const auto q=query(f,3);EcsQuery cursor{};EcsBatch batch{};
    CHECK(ecs_query_begin(f.world,{q.required,q.nr},{q.excluded,q.ne},&cursor)==ECS_OK);
#ifdef VEINGINE_ECS_CHECK_ACCESS
    EcsAccess access[component_count]{};uint32_t n=0;
    for(EcsComponent id=0;id<component_count;++id){
        bool exists=false;
        for(uint32_t i=0;i<q.nr;++i)exists|=q.required[i]==id;
        for(uint32_t i=0;i<q.ne;++i)exists|=q.excluded[i]==id;
        if(exists)access[n++]={id,EcsAccessMode::Read};
    }
    EcsAccessScope scope{};
    CHECK(ecs_lock_structure(f.world)&&ecs_access_begin(&scope,f.world,access,n-1));
    CHECK(ecs_query_next(&cursor,&batch)==ECS_INVALID&&!batch.count&&!ecs_access_end(&scope));
    CHECK(ecs_access_begin(&scope,f.world,access,n));
    CHECK(ecs_query_next(&cursor,&batch)==ECS_OK&&ecs_batch_column_const(&batch,f.value,nullptr)&&ecs_access_end(&scope));
    ecs_unlock_structure(f.world);
#else
    CHECK(ecs_query_next(&cursor,&batch)==ECS_OK);
#endif
    CHECK(ecs_add(f.world,f.rows[table_count*rows_per_table],f.dense[0],nullptr)==ECS_OK);
    CHECK(ecs_query_next(&cursor,&batch)==ECS_STALE&&!batch.count);
}
}
int main(){
    Fixture f{};create(f);const auto bytes=ecs_stats(f.world).allocated_bytes;
    for(uint32_t i=0;i<13;++i)verify(f,query(f,i));
    CHECK(ecs_stats(f.world).allocated_bytes==bytes);
    lifetime(f);ecs_destroy(f.world);
    puts("Archetype queries: exact native membership, row order, interleaved sparse and dense terms, empty tables, checked access and staleness PASS");
}
