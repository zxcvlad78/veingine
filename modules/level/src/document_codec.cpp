#include "document_detail.hpp"
#include "veingine/memory/aligned.hpp"
#include "veingine/algorithm/sorted_insert.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/assets/file.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace veingine::level {
using namespace detail;
namespace {
constexpr unsigned char magic[]{'V', 'E', 'I', 'N', 'D', 'O', 'C', 0};
constexpr uint32_t format_version = 3;
constexpr uint32_t text_format_version = 2;
constexpr size_t transform_fields = 10;
constexpr size_t header_size = sizeof(magic) + 2 * sizeof(uint32_t) + sizeof(uint64_t);
constexpr size_t max_record_size = 2 * sizeof(uint64_t) + transform_fields * sizeof(uint32_t) +
                                   2 * sizeof(uint32_t) + sizeof(Object::name) - 1 + sizeof(Object::mesh) - 1;

static bool write_bytes(FILE *file, const void *bytes, size_t n) { return fwrite(bytes, 1, n, file) == n; }
static bool read_bytes(FILE *file, void *bytes, size_t n) { return fread(bytes, 1, n, file) == n; }
static bool write_u32(FILE *file, uint32_t v) {
    unsigned char b[4];
    for (unsigned i = 0; i < sizeof(b); ++i)
        b[i] = static_cast<unsigned char>(v >> (i * 8));
    return write_bytes(file, b, sizeof(b));
}
static bool write_u64(FILE *file, uint64_t v) {
    return write_u32(file, static_cast<uint32_t>(v)) && write_u32(file, static_cast<uint32_t>(v >> 32));
}
static bool read_u32(FILE *file, uint32_t *out) {
    unsigned char b[4]{};
    if (!read_bytes(file, b, sizeof(b)))
        return false;
    uint32_t v = 0;
    for (unsigned i = 0; i < sizeof(b); ++i)
        v |= uint32_t(b[i]) << (i * 8);
    *out = v;
    return true;
}
static bool read_u64(FILE *file, uint64_t *out) {
    uint32_t lo{}, hi{};
    if (!read_u32(file, &lo) || !read_u32(file, &hi))
        return false;
    *out = uint64_t(lo) | (uint64_t(hi) << 32);
    return true;
}
static_assert(sizeof(float) == sizeof(uint32_t) && FLT_RADIX == 2 && FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128,
              "document format requires IEEE binary32");
static bool read_float(FILE *file, float *value) {
    uint32_t bits{};
    if (!read_u32(file, &bits))
        return false;
    memcpy(value, &bits, sizeof(bits));
    return true;
}
static bool write_string(FILE *file, const char *text, size_t capacity) {
    const size_t n = strnlen(text, capacity);
    return n < capacity && n <= UINT32_MAX && write_u32(file, static_cast<uint32_t>(n)) &&
           write_bytes(file, text, n);
}
static bool read_string(FILE *file, char *out, size_t capacity) {
    uint32_t n{};
    if (!read_u32(file, &n) || n >= capacity || !read_bytes(file, out, n) || memchr(out, 0, n))
        return false;
    out[n] = 0;
    return true;
}
static bool read_object(FILE *file, Object *out) {
    Object o{};
    if (!read_u64(file, &o.id) || !read_u64(file, &o.parent) || !read_string(file, o.name, sizeof(o.name)) ||
        !read_string(file, o.mesh, sizeof(o.mesh)))
        return false;
    auto &t = o.transform;
    float *fields[]{&t.translation.x, &t.translation.y, &t.translation.z, &t.rotation.x, &t.rotation.y,
                    &t.rotation.z,    &t.rotation.w,    &t.scale.x,       &t.scale.y,    &t.scale.z};
    for (float *v : fields)
        if (!read_float(file, v))
            return false;
    return validated(o, out);
}
// V3 records use the shared schema binary codec and signature. V2 reader is
// retained solely for old level migration. Runtime handles and native padding
// never appear in files; the temporary buffers are reused per record.
struct CodecEntry {
    const veingine::schema::Schema *schema;
    uint32_t index;
    ecs::EcsComponent component;
    size_t snapshot_offset,wire_size;
    uint64_t signature;
};
struct Codec {
    CodecEntry *entries;
    const CodecEntry **ordered; // reader by stable key, writer by native ID
    char *key, *text;
    unsigned char *component, *snapshot, *wire;
    bool *seen, *fields;
    size_t key_capacity, text_capacity, component_capacity, snapshot_capacity, wire_capacity;
    uint32_t field_capacity, schema_count, required_count;
    uint64_t max_record;
};
static void codec_destroy(Codec &c) {
    free(c.ordered);
    free(c.entries);
    free(c.key);
    free(c.text);
    memory::free_aligned(c.component);
    free(c.wire);
    free(c.snapshot);
    free(c.seen);
    free(c.fields);
    c = {};
}
static bool add_size(uint64_t &n, uint64_t v) {
    if (v > UINT64_MAX - n)
        return false;
    n += v;
    return true;
}
static bool key_size(Codec &c, const char *key, uint64_t &n) {
    const size_t size = strlen(key);
    if (size >= UINT32_MAX || !add_size(n, sizeof(uint32_t)) || !add_size(n, size))
        return false;
    if (size + 1 > c.key_capacity)
        c.key_capacity = size + 1;
    return true;
}
static int compare_codec_keys(const void *a,const void *b){
    const auto *lhs=*static_cast<const CodecEntry *const *>(a);
    const auto *rhs=*static_cast<const CodecEntry *const *>(b);
    return strcmp(lhs->schema->key,rhs->schema->key);
}
static const CodecEntry *codec_find(const Codec &c,const char *key){
    uint32_t lo=0,hi=c.schema_count;
    while(lo<hi){
        const uint32_t mid=lo+(hi-lo)/2;
        const int cmp=strcmp(c.ordered[mid]->schema->key,key);
        if(cmp<0)lo=mid+1;else hi=mid;
    }
    return lo<c.schema_count&&!strcmp(c.ordered[lo]->schema->key,key)?c.ordered[lo]:nullptr;
}
// A small fixed row buffer is only a fast path; wider compositions still
// use the complete authored scan. No persistent component index is added.
constexpr uint32_t row_projection_capacity=64;
constexpr uint32_t projection_threshold=16;
static int compare_codec_components(const void *a,const void *b){
    const auto *lhs=*static_cast<const CodecEntry *const *>(a);
    const auto *rhs=*static_cast<const CodecEntry *const *>(b);
    return lhs->component<rhs->component?-1:lhs->component>rhs->component?1:0;
}
static const CodecEntry *codec_find_component(const Codec &c,ecs::EcsComponent id){
    uint32_t lo=0,hi=c.schema_count;
    while(lo<hi){
        const uint32_t mid=lo+(hi-lo)/2;
        if(c.ordered[mid]->component<id)lo=mid+1;else hi=mid;
    }
    return lo<c.schema_count&&c.ordered[lo]->component==id?c.ordered[lo]:nullptr;
}
static bool codec_create(const State &s, Codec &c, bool reading,uint32_t version=format_version) {
    constexpr size_t numeric_text_capacity=64;
    const bool legacy=version==text_format_version;
    if(s.custom_count>UINT32_MAX-builtin_count)return false;
    c.schema_count=builtin_count+s.custom_count;c.snapshot_capacity=s.snapshot_bytes;
    c.key_capacity=c.component_capacity=c.field_capacity=c.wire_capacity=1;
    c.text_capacity=numeric_text_capacity;
    size_t alignment=sizeof(void *);
    c.max_record=sizeof(ObjectId)+sizeof(uint32_t);
    for(uint32_t i=0;i<c.schema_count;++i){
        const auto &schema=*schema_at(s,i);
        if(!key_size(c,schema.key,c.max_record)||!add_size(c.max_record,sizeof(uint32_t)))return false;
        if(schema.storage.alignment>alignment)alignment=schema.storage.alignment;
        if(schema.storage.size>c.component_capacity)c.component_capacity=schema.storage.size;
        if(legacy){
            if(schema.property_count>c.field_capacity)c.field_capacity=schema.property_count;
            for(uint32_t j=0;j<schema.property_count;++j){
                const auto &p=schema.properties[j];
                const size_t cap=p.type==veingine::schema::PropertyType::text?p.text_capacity:numeric_text_capacity;
                if(cap>UINT32_MAX||!key_size(c,p.key,c.max_record)||!add_size(c.max_record,2*sizeof(uint32_t))||!add_size(c.max_record,cap-1))return false;
                if(cap>c.text_capacity)c.text_capacity=cap;
            }
        }else{
            size_t wire{};
            if(!veingine::schema::schema_wire_size(schema,&wire)||wire>UINT32_MAX||!add_size(c.max_record,sizeof(uint64_t))||!add_size(c.max_record,wire))return false;
            if(wire>c.wire_capacity)c.wire_capacity=wire;
        }
    }
    // Stable-key resolution and packed native snapshot offsets are prepared
    // once, not rescanned for each component on every input object.
    if(size_t(c.schema_count)>SIZE_MAX/sizeof(CodecEntry)||
       size_t(c.schema_count)>SIZE_MAX/sizeof(*c.ordered))return false;
    c.entries=static_cast<CodecEntry *>(malloc(size_t(c.schema_count)*sizeof(CodecEntry)));
    if(reading||c.schema_count>projection_threshold)c.ordered=static_cast<const CodecEntry **>(malloc(size_t(c.schema_count)*sizeof(*c.ordered)));
    if(!c.entries||(reading&&!c.ordered)){codec_destroy(c);return false;}
    size_t offset=0;
    for(uint32_t i=0;i<c.schema_count;++i){
        auto &entry=c.entries[i];
        entry={schema_at(s,i),i,component_at(s,i),offset,0,0};
        c.required_count+=entry.schema->required;
        if(!legacy){
            if(!veingine::schema::schema_wire_size(*entry.schema,&entry.wire_size)){
                codec_destroy(c);return false;
            }
            entry.signature=veingine::schema::schema_wire_signature(*entry.schema);
        }
        if(i>=builtin_count){
            if(offset>=c.snapshot_capacity||entry.schema->storage.size>c.snapshot_capacity-offset-1){
                codec_destroy(c);return false;
            }
            offset+=1+entry.schema->storage.size;
        }
        if(c.ordered)c.ordered[i]=&entry;
    }
    if(offset!=c.snapshot_capacity){codec_destroy(c);return false;}
    if(c.ordered)qsort(c.ordered,c.schema_count,sizeof(*c.ordered),reading?compare_codec_keys:compare_codec_components);
    if(!legacy)c.wire=static_cast<unsigned char *>(malloc(c.wire_capacity));
    if(reading){
        c.key=static_cast<char *>(malloc(c.key_capacity));
        c.component=static_cast<unsigned char *>(memory::allocate_aligned(c.component_capacity,alignment));
        c.snapshot=c.snapshot_capacity?static_cast<unsigned char *>(malloc(c.snapshot_capacity)):nullptr;
        c.seen=static_cast<bool *>(malloc(size_t(c.schema_count)*sizeof(bool)));
        if(legacy){c.text=static_cast<char *>(malloc(c.text_capacity));c.fields=static_cast<bool *>(malloc(size_t(c.field_capacity)*sizeof(bool)));}
    }
    if((!legacy&&!c.wire)||(reading&&(!c.key||!c.component||(c.snapshot_capacity&&!c.snapshot)||!c.seen||(legacy&&(!c.fields||!c.text))))){
        codec_destroy(c);return false;
    }
    return true;
}
// Copy actual native membership, map only authored schemas to their
// existing codec entries, and order by authored ordinal (not by native ID
// or schema key). Required schemas are checked with the same membership.
static bool project_row(const State &s,ecs::EcsEntity entity,const Codec &c,
                        uint32_t *ordinals,uint32_t &present,uint32_t &required){
    if(!c.ordered)return false;
    const uint32_t quarter=c.schema_count/4;
    const uint32_t budget=quarter<row_projection_capacity?quarter:row_projection_capacity;
    uint32_t count{};
    if(ecs::ecs_entity_components(s.world,entity,ordinals,budget,c.schema_count/2,&count)!=ecs::ECS_OK)return false;
    for(uint32_t i=0;i<count;++i){
        const auto *entry=codec_find_component(c,ordinals[i]);
        if(!entry)continue; // Runtime-only native component.
        required+=entry->schema->required;
        algorithm::insert_sorted_u32(ordinals,present,entry->index);++present;
    }
    return true;
}
static bool write_component(FILE *file,const State &s,ecs::EcsEntity e,ObjectId parent,Codec &c,uint32_t i){
    const auto &entry=c.entries[i];
    const auto &schema=*entry.schema;
    ParentValue parent_value{};
    const void *value=schema_value(s,e,i,parent,&parent_value);
    const size_t wire=entry.wire_size;
    return wire<=c.wire_capacity&&wire<=UINT32_MAX&&
           veingine::schema::schema_wire_encode(schema,value,c.wire,wire)&&
           write_string(file,schema.key,strlen(schema.key)+1)&&
           write_u64(file,entry.signature)&&write_u32(file,uint32_t(wire))&&write_bytes(file,c.wire,wire);
}
static bool write_v3(FILE *file, const State &s, uint32_t at, Codec &c) {
    Object o{}, canonical{};
    if (!read_at(s, at, &o) || !validated(o, &canonical))
        return false;
    auto e = s.index[at].entity;
    uint32_t present=0,required=0,ordinals[row_projection_capacity];
    if(project_row(s,e,c,ordinals,present,required)){
        if(required!=c.required_count)return false;
    }else{
        // Also reuse the bounded row buffer on the scan path, avoiding
        // repeated native membership checks for ordinary compositions.
        for(uint32_t i=0;i<c.schema_count;++i){
            const auto &entry=c.entries[i];
            if(ecs::ecs_has(s.world,e,entry.component)){
                if(present<row_projection_capacity)ordinals[present]=i;
                ++present;
            }else if(entry.schema->required)return false;
        }
    }
    if(!write_u64(file,o.id)||!write_u32(file,present))return false;
    if(present<=row_projection_capacity){
        for(uint32_t i=0;i<present;++i)
            if(!write_component(file,s,e,o.parent,c,ordinals[i]))return false;
    }else{
        for(uint32_t i=0;i<c.schema_count;++i)
            if(ecs::ecs_has(s.world,e,c.entries[i].component)&&!write_component(file,s,e,o.parent,c,i))return false;
    }
    return true;
}
static bool read_record(FILE *file, const State &s, Codec &c, uint32_t version, Object *out, bool *mesh_present,
                        DecodedComponent *decoded,uint32_t capacity,uint32_t &decoded_count) {
    Object o{};
    uint32_t present{},required=0;decoded_count=0;
    if (c.schema_count < builtin_count || s.custom_count != c.schema_count - builtin_count ||
        s.snapshot_bytes != c.snapshot_capacity || !c.seen || (version==text_format_version&&!c.fields) || !c.component ||
        (s.custom_count && (!c.snapshot || c.snapshot_capacity < s.custom_count)))
        return false;
    const uint32_t schema_count = c.schema_count;
    if (!read_u64(file, &o.id) || !read_u32(file, &present) || present > schema_count)
        return false;
    // A dense row cannot fit even after excluding every builtin. Skip
    // building a sparse view on that path; no extra per-component writes.
    const bool project=capacity&&present<=capacity+builtin_count;
    memset(c.seen, 0, size_t(schema_count) * sizeof(bool));
    for (uint32_t i = 0; i < present; ++i) {
        if (!read_string(file, c.key, c.key_capacity))
            return false;
        const auto *entry=codec_find(c,c.key);
        if(!entry||c.seen[entry->index])return false;
        const uint32_t index=entry->index;
        c.seen[index]=true;
        const auto &schema=*entry->schema;
        required+=schema.required;
        if(schema.storage.size>c.component_capacity)return false;
        if(schema.initial)memcpy(c.component,schema.initial,schema.storage.size);
        else memset(c.component,0,schema.storage.size);
        if(version==format_version){
            uint64_t signature{};uint32_t count{};
            if(!read_u64(file,&signature)||signature!=entry->signature||
               !read_u32(file,&count)||count!=entry->wire_size||count>c.wire_capacity||
               !read_bytes(file,c.wire,count)||!veingine::schema::schema_wire_decode(schema,c.wire,count,c.component))return false;
        }else{
            uint32_t count{};
            if(!read_u32(file,&count)||count!=schema.property_count||count>c.field_capacity)return false;
            memset(c.fields,0,size_t(count)*sizeof(bool));
            for(uint32_t j=0;j<count;++j){
                if(!read_string(file,c.key,c.key_capacity))return false;
                uint32_t field=0;while(field<count&&strcmp(schema.properties[field].key,c.key))++field;
                if(field==count||c.fields[field])return false;
                c.fields[field]=true;const auto &p=schema.properties[field];uint32_t type{};
                if(!read_u32(file,&type)||type!=static_cast<uint32_t>(p.type)||!read_string(file,c.text,c.text_capacity)||
                   !veingine::schema::property_parse(p,c.component,c.text))return false;
            }
        }
        if(!veingine::schema::schema_value_valid(schema,c.component))return false;
        switch (index) {
        case identity_schema: {
            Metadata m{};
            memcpy(&m, c.component, sizeof(m));
            memcpy(o.name, m.name, sizeof(o.name));
            break;
        }
        case parent_schema: {
            ParentValue p{};
            memcpy(&p, c.component, sizeof(p));
            o.parent = p.id;
            break;
        }
        case transform_schema:
            memcpy(&o.transform, c.component, sizeof(o.transform));
            break;
        case mesh_schema:
            memcpy(o.mesh, c.component, sizeof(o.mesh));
            break;
        default: {
            const size_t offset=entry->snapshot_offset;
            if (!c.snapshot || offset >= c.snapshot_capacity ||
                schema.storage.size > c.snapshot_capacity - offset - 1)
                return false;
            if (schema.storage.size)
                memcpy(c.snapshot + offset + 1, c.component, schema.storage.size);
            if(project){
                if(decoded_count<capacity)
                    decoded[decoded_count]={index-builtin_count,schema.storage.size?c.snapshot+offset+1:nullptr};
                ++decoded_count;
            }
            break;
        }
        }
    }
    if(required!=c.required_count)return false;
    *mesh_present=c.seen[mesh_schema];
    // The existing dense native offsets remain valid until the next record.
    // Avoid materializing all absent history flags for ordinary sparse rows.
    if(project&&decoded_count<=capacity){
        algorithm::heap_sort(decoded,decoded_count,[](const auto &a,const auto &b){return a.index<b.index;});
        return validated(o,out);
    }
    decoded_count=capacity+1; // packed fallback selected
    // A V2 record may supply schemas in any order. Properties were decoded
    // into dense reusable offsets above; compact in-place into the same
    // packed representation used by undo/redo (write offset <= read offset).
    size_t read = 0, write = 0;
    for (uint32_t i = builtin_count; i < c.schema_count; ++i) {
        const bool present = c.seen[i];
        const size_t size = c.entries[i].schema->storage.size;
        if (!c.snapshot || read >= c.snapshot_capacity || write > read ||
            size > c.snapshot_capacity - read - 1)
            return false;
        c.snapshot[write++] = present;
        if (present && size) {
            memmove(c.snapshot + write, c.snapshot + read + 1, size);
            write += size;
        }
        read += 1 + size;
    }
    if (read != c.snapshot_capacity)
        return false;
    return validated(o, out);
}
} // namespace

static bool save_document(const Document *d,const char *path,bool create_only){
    if(!d||!path||!*path)return false;
    Codec codec{};
    if(!codec_create(d->state,codec,false))return false;
    struct SaveContext {const Document *document;Codec *codec;};
    SaveContext context{d,&codec};
    const bool ok=veingine::assets::write_file_atomic(path,create_only,[](FILE *file,void *opaque){
        const auto &ctx=*static_cast<SaveContext *>(opaque);const auto *doc=ctx.document;
        bool written=write_bytes(file,magic,sizeof(magic))&&write_u32(file,format_version)&&
                     write_u32(file,doc->state.count)&&write_u64(file,doc->next_id);
        for(uint32_t i=0;written&&i<doc->state.count;++i)written=write_v3(file,doc->state,i,*ctx.codec);
        return written;
    },&context);
    codec_destroy(codec);return ok;
}
bool document_save(const Document *d,const char *path){return save_document(d,path,false);}
bool document_save_new(const Document *d,const char *path){return save_document(d,path,true);}
bool document_load(Document *d, const char *path) {
    if (!mutable_document(d) || !path || !*path)
        return false;
    const int fd = veingine::assets::open_regular_readonly(path);
    if (fd < 0)
        return false;
    struct stat info{};
    if (fstat(fd, &info) || !S_ISREG(info.st_mode) || info.st_size < 0) {
        close(fd);
        return false;
    }
    FILE *file = fdopen(fd, "rb");
    if (!file) {
        close(fd);
        return false;
    }
    unsigned char signature[sizeof(magic)]{};
    uint32_t version{}, count{};
    ObjectId next{};
    bool ok = read_bytes(file, signature, sizeof(signature)) && !memcmp(signature, magic, sizeof(magic)) &&
              read_u32(file, &version) && (version == 1 || version == text_format_version || version == format_version) &&
              read_u32(file, &count) && count <= d->state.capacity && read_u64(file, &next) && next != 0;
    State staging{};
    Codec codec{};
    ObjectId *parents = nullptr;
    if (ok && version != 1)
        ok = codec_create(d->state, codec, true,version);
    const uint64_t max_record = version == 1 ? max_record_size : codec.max_record;
    if (ok && (!max_record || (count && max_record > (UINT64_MAX - header_size) / count) ||
               uint64_t(info.st_size) > header_size + uint64_t(count) * max_record))
        ok = false;
    if (ok) {
        ok = create_state(staging, d->state.capacity, d->extra_entities, d->extra_components,
                          d->extra_archetypes, d->state.custom, d->state.custom_count);
        if (ok && count) {
            parents = static_cast<ObjectId *>(malloc(size_t(count) * sizeof(ObjectId)));
            ok = parents != nullptr;
        }
    }
    ObjectId previous = 0;
    DecodedComponent decoded[row_projection_capacity];
    const uint32_t quarter=codec.schema_count/4;
    const uint32_t decoded_capacity=codec.schema_count<=projection_threshold?0:
        (quarter<row_projection_capacity?quarter:row_projection_capacity);
    for (uint32_t i = 0; ok && i < count; ++i) {
        Object o{};
        bool mesh_present{};uint32_t decoded_count{};
        if (version == 1) {
            ok = read_object(file, &o);
            mesh_present = o.mesh[0] != 0;
        } else
            ok = read_record(file, staging, codec, version, &o, &mesh_present,decoded,decoded_capacity,decoded_count);
        ok = ok && o.id > previous && o.id < next && o.parent != o.id;
        if (!ok)
            break;
        previous = o.id;
        parents[i] = o.parent;
        o.parent = 0; // forward parent references resolved after population
        if(version!=1&&decoded_count<=decoded_capacity)
            ok=insert(staging,o,mesh_present,nullptr,decoded,decoded_count);
        else
            ok=insert(staging,o,mesh_present,version==1?nullptr:codec.snapshot);
    }
    if (ok) {
        struct stat after{};
        ok = fgetc(file) == EOF && !ferror(file) && fstat(fd, &after) == 0 && info.st_size == after.st_size &&
             info.st_mtim.tv_sec == after.st_mtim.tv_sec && info.st_mtim.tv_nsec == after.st_mtim.tv_nsec &&
             info.st_ctim.tv_sec == after.st_ctim.tv_sec && info.st_ctim.tv_nsec == after.st_ctim.tv_nsec;
    }
    if (fclose(file) != 0)
        ok = false;
    for (uint32_t i = 0; ok && i < count; ++i) {
        scene::Parent link{};
        ok = resolve_parent(staging, parents[i], &link) &&
             ecs::ecs_set(staging.world, staging.index[i].entity, staging.scene.parent, &link) == ecs::ECS_OK;
    }
    free(parents);
    codec_destroy(codec);
    if (ok)
        ok = scene::hierarchy_update(staging.hierarchy, staging.world, staging.scene) == scene::HIERARCHY_OK;
    if (!ok) {
        release(staging);
        return false;
    }
    const uint64_t generation = allocate_document_identity();
    if (!generation) { release(staging); return false; }
    release(d->state);
    d->state = staging;
    d->world_generation = generation;
    d->next_id = next;
    clear_history(d);
    d->content_state = ++d->revision;
    return true;
}
} // namespace veingine::level
