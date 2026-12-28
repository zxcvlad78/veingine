#include "schema_detail.hpp"
#include "veingine/schema/asset.hpp"
#include "veingine/assets/file.hpp"
#include "veingine/assets/file_io.hpp"
#include "veingine/assets/file_metadata.hpp"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace veingine::schema {
using detail::width;
using detail::key_valid;
using detail::decimal;
using detail::power2;
using detail::equal;
namespace {
// Bounds hostile project input without embedding any project-specific limits.
constexpr SchemaFileLimits default_file_limits{};
constexpr size_t max_file_bytes = default_file_limits.source_bytes;
constexpr size_t max_default_bytes = default_file_limits.default_bytes;
bool align_size(size_t n, size_t a, size_t *out) {
    if (!power2(a) || n > SIZE_MAX - (a - 1))
        return false;
    *out = (n + a - 1) & ~(a - 1);
    return true;
}
int compare_schemas(const void *a, const void *b) {
    return strcmp((*static_cast<const Schema *const *>(a))->key,
                  (*static_cast<const Schema *const *>(b))->key);
}
} // namespace

struct SchemaFile {
    bool arena_owned;
    char *source;
    Schema *schemas;
    Property *properties;
    void **defaults;
    uint32_t count;
    SchemaRequirement *requirements;
    uint32_t requirement_count;
};

void schema_file_destroy(SchemaFile *f) {
    if (!f||f->arena_owned)
        return;
    if (f->defaults)
        for (uint32_t i = 0; i < f->count; ++i)
            free(f->defaults[i]);
    free(f->defaults);
    free(f->properties);
    free(f->requirements);
    free(f->schemas);
    free(f->source);
    free(f);
}
const Schema *schema_file_data(const SchemaFile *f, uint32_t *count) {
    if (count)
        *count = f ? f->count : 0;
    return f ? f->schemas : nullptr;
}

const SchemaRequirement *schema_file_requirements(const SchemaFile *f,uint32_t *count){
    if(count)*count=f?f->requirement_count:0;
    return f?f->requirements:nullptr;
}

namespace {
void error_text(char *error, size_t capacity, size_t line, const char *message) {
    if (error && capacity) {
        if (line)
            snprintf(error, capacity, "line %zu: %s", line, message);
        else
            snprintf(error, capacity, "%s", message);
    }
}
SchemaFile *fail(SchemaFile *f, char *error, size_t capacity, size_t line, const char *message) {
    error_text(error, capacity, line, message);
    schema_file_destroy(f);
    return nullptr;
}
bool read_source(const char *path, char **source) {
    if (!path || !*path)
        return false;
    const int fd = veingine::assets::open_regular_readonly(path);
    if (fd < 0)
        return false;
    assets::FileMetadata before{}, after{};
    bool ok = assets::file_observe(fd, before) == 0 && before.regular && before.data.size > 0 &&
              uintmax_t(before.data.size) <= max_file_bytes;
    size_t n = ok ? size_t(before.data.size) : 0;
    auto *buf = ok ? static_cast<char *>(malloc(n + 1)) : nullptr;
    ok = buf != nullptr;
    if (ok)
        ok = assets::file_read_exact(fd, buf, n);
    if (ok)
        ok = assets::file_observe(fd, after) == 0 && assets::file_same_size_and_times(before, after) && !memchr(buf, 0, n);
    close(fd);
    if (!ok) {
        free(buf);
        return false;
    }
    buf[n] = 0;
    *source = buf;
    return true;
}
bool parse_type(char *s, Property *p,size_t default_limit) {
    constexpr const char *scalars[] = {"f32", "f64", "i32", "u32", "i64", "u64", "boolean"};
    for (uint8_t i = 0; i < sizeof(scalars) / sizeof(*scalars); ++i) {
        if (equal(s, scalars[i])) {
            p->type = static_cast<PropertyType>(i);
            return true;
        }
    }
    const char *capacity{};
    if (!strncmp(s,"text:",5))capacity=s+5;
    else if(!strncmp(s,"asset:",6)){
        char *kind=s+6,*separator=strchr(kind,':');
        if(!separator)return false;
        *separator=0;
        if(!key_valid(kind))return false;
        p->asset_kind=kind;capacity=separator+1;
    }else return false;
    if(!decimal(capacity,false,false))return false;
    errno=0;
    const uintmax_t cap=strtoumax(capacity,nullptr,10);
    if (errno || !cap || cap > default_limit)
        return false;
    p->type = PropertyType::text;
    p->text_capacity = size_t(cap);
    return true;
}
void *file_storage(assets::AssetArena *arena,size_t count,size_t item,size_t alignment){
    if(!count||!item||count>SIZE_MAX/item)return nullptr;
    if(!arena)return calloc(count,item);
    auto *p=assets::asset_allocate(arena,count*item,alignment);
    if(p)memset(p,0,count*item);
    return p;
}
SchemaFile *parse_schema_source(SchemaFile *f,assets::AssetArena *arena,const SchemaFileLimits &limits,
                                char *error,size_t capacity) {
    // Exact capacities from the file's line prefixes; malformed prefixes are
    // rejected in the parse pass before any descriptor is stored.
    uint32_t components = 0, fields = 0, requirements = 0;
    for (const char *line = f->source; *line;) {
        if (!strncmp(line, "component\t", 10))
            ++components;
        if (!strncmp(line, "field\t", 6))
            ++fields;
        if (!strncmp(line,"require\t",8))
            ++requirements;
        const char *next = strchr(line, '\n');
        if (!next)
            break;
        line = next + 1;
    }
    if(components>limits.max_components||fields>limits.max_fields||requirements>limits.max_requirements)
        return fail(f,error,capacity,0,"schema descriptor count exceeds budget");
    if (components) {
        f->schemas = static_cast<Schema *>(file_storage(arena,components,sizeof(Schema),alignof(Schema)));
        if(!arena)f->defaults = static_cast<void **>(file_storage(nullptr,components,sizeof(void *),alignof(void *)));
    }
    if(requirements)
        f->requirements=static_cast<SchemaRequirement *>(file_storage(arena,requirements,sizeof(SchemaRequirement),alignof(SchemaRequirement)));
    if (fields)
        f->properties = static_cast<Property *>(file_storage(arena,fields,sizeof(Property),alignof(Property)));
    auto **values =
        fields ? static_cast<const char **>(malloc(size_t(fields) * sizeof(const char *))) : nullptr;
    if ((components && (!f->schemas || (!arena&&!f->defaults))) || (fields && (!f->properties || !values)) || (requirements&&!f->requirements)) {
        free(values);
        return fail(f, error, capacity, 0, "schema descriptor allocation failed");
    }
    uint32_t field_count = 0;
    size_t line_no = 0, total_defaults = 0;
    bool header = false,require_format=false;
    Schema *current = nullptr;
    const char *reason = nullptr;
    for (char *line = f->source; *line;) {
        ++line_no;
        char *next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        size_t length = strlen(line);
        if (length && line[length - 1] == '\r')
            line[--length] = 0;
        if (!length || *line == '#') {
            if (!next)
                break;
            line = next;
            continue;
        }
        char *tokens[6] = {line};
        uint32_t count = 1;
        for (char *p = line; *p; ++p) {
            if (*p != '\t')
                continue;
            *p = 0;
            if (count == sizeof(tokens) / sizeof(*tokens)) {
                reason = "too many columns";
                break;
            }
            tokens[count++] = p + 1;
        }
        if (reason)
            break;
        if (!header) {
            if (count != 2 || !equal(tokens[0], "veingine-schema") || (!equal(tokens[1], "1")&&(!equal(tokens[1],"2")||!limits.max_requirements))) {
                reason = "expected veingine-schema<TAB>1 or 2";
                break;
            }
            header = true;require_format=equal(tokens[1],"2");
        } else if (equal(tokens[0], "component")) {
            if (current || (count != 5&&count!=6) || f->count == components ||
                (!equal(tokens[3], "sparse") && !equal(tokens[3], "archetype")) ||
                (!equal(tokens[4], "required") && !equal(tokens[4], "optional"))) {
                reason = "invalid component declaration";
                break;
            }
            current = &f->schemas[f->count++];
            *current = {tokens[1],
                        tokens[2],
                        f->properties ? f->properties + field_count : nullptr,
                        nullptr,
                        {0, 1, equal(tokens[3], "sparse") ? ecs::ECS_SPARSE : ecs::ECS_ARCHETYPE},
                        0,
                        equal(tokens[4], "required")};
            if(count==6){
                errno=0;
                const auto version=decimal(tokens[5],false,false)?strtoumax(tokens[5],nullptr,10):0;
                if(errno||!version||version>UINT32_MAX){reason="invalid semantic schema version";break;}
                current->version=uint32_t(version);
            }
        } else if (equal(tokens[0], "field")) {
            if (!current || count != 5 || field_count == fields) {
                reason = "invalid field declaration";
                break;
            }
            Property p{tokens[1], tokens[2], {}, 0, 0};
            if (!parse_type(tokens[3], &p,limits.default_bytes)) {
                reason = "unknown field type or invalid text capacity";
                break;
            }
            const auto w = width(p);
            if (!align_size(current->storage.size, w.alignment, &p.offset) || p.offset > limits.default_bytes ||
                w.size > limits.default_bytes - p.offset) {
                reason = "component layout exceeds byte limit";
                break;
            }
            current->storage.size = p.offset + w.size;
            if (w.alignment > current->storage.alignment)
                current->storage.alignment = w.alignment;
            f->properties[field_count] = p;
            values[field_count++] = tokens[4];
            ++current->property_count;
        } else if(equal(tokens[0],"require")){
            if(!require_format||!current||count!=2||f->requirement_count==requirements||!key_valid(tokens[1])||equal(current->key,tokens[1])){
                reason="invalid insertion-time requirement";break;
            }
            f->requirements[f->requirement_count++]={current->key,tokens[1]};
        } else if (equal(tokens[0], "end")) {
            if (!current || count != 1) {
                reason = "unexpected end";
                break;
            }
            size_t bytes{};
            if (!align_size(current->storage.size, current->storage.alignment, &bytes) ||
                bytes > limits.default_bytes - total_defaults) {
                reason = "default storage exceeds byte limit";
                break;
            }
            current->storage.size = bytes;
            if (!schema_valid(*current)) {
                reason = "invalid schema, duplicate key or overlapping field";
                break;
            }
            if (bytes) {
                void *initial = file_storage(arena,1,bytes,current->storage.alignment);
                if (!initial) {
                    reason = "default allocation failed";
                    break;
                }
                if(f->defaults)f->defaults[f->count - 1] = initial;
                current->initial = initial;
                total_defaults += bytes;
                const uint32_t offset = field_count - current->property_count;
                for (uint32_t i = 0; i < current->property_count; ++i)
                    if (!property_parse(current->properties[i], initial, values[offset + i])) {
                        reason = "invalid field default";
                        break;
                    }
                if (reason)
                    break;
            }
            current = nullptr;
        } else {
            reason = "unknown directive";
            break;
        }
        if (!next)
            break;
        line = next;
    }
    free(values);
    if (!reason && (!header || current))
        reason = "missing header or component end";
    if (!reason && f->count > 1) {
        auto **ordered = static_cast<const Schema **>(malloc(size_t(f->count) * sizeof(const Schema *)));
        if (!ordered)
            reason = "schema key validation allocation failed";
        else {
            for (uint32_t i = 0; i < f->count; ++i)
                ordered[i] = &f->schemas[i];
            qsort(ordered, f->count, sizeof(*ordered), compare_schemas);
            for (uint32_t i = 1; i < f->count; ++i)
                if (equal(ordered[i - 1]->key, ordered[i]->key)) {
                    reason = "duplicate component key";
                    break;
                }
            free(ordered);
        }
    }
    if(!reason&&f->requirement_count>1){
        qsort(f->requirements,f->requirement_count,sizeof(SchemaRequirement),[](const void *a,const void *b){
            const auto &x=*static_cast<const SchemaRequirement *>(a),&y=*static_cast<const SchemaRequirement *>(b);
            const int key=strcmp(x.component,y.component);return key?key:strcmp(x.required,y.required);
        });
        for(uint32_t i=1;i<f->requirement_count;++i)if(equal(f->requirements[i-1].component,f->requirements[i].component)&&
            equal(f->requirements[i-1].required,f->requirements[i].required)){reason="duplicate insertion-time requirement";break;}
    }
    return reason ? fail(f, error, capacity, line_no, reason) : f;
}
SchemaFile *decode_source(const void *source,size_t bytes,assets::AssetArena *arena,const SchemaFileLimits &limits,
                          char *error,size_t capacity){
    error_text(error,capacity,0,"");
    if(!schema_file_limits_valid(limits)||!source||!bytes||bytes>limits.source_bytes||memchr(source,0,bytes))
        return fail(nullptr,error,capacity,0,"invalid schema source or byte limit");
    auto *f=static_cast<SchemaFile *>(file_storage(arena,1,sizeof(SchemaFile),alignof(SchemaFile)));
    if(!f)return fail(nullptr,error,capacity,0,"schema allocation failed");
    f->arena_owned=arena!=nullptr;
    f->source=static_cast<char *>(file_storage(arena,bytes+1,sizeof(char),alignof(char)));
    if(!f->source)return fail(f,error,capacity,0,"schema source allocation failed");
    memcpy(f->source,source,bytes);
    return parse_schema_source(f,arena,limits,error,capacity);
}
assets::AssetError decode_asset(const assets::AssetInput &input,assets::AssetArena *arena,void *user,void **out){
    if(!out||!arena)return {assets::ASSET_INVALID,0};
    *out=nullptr;
    const auto &limits=user?*static_cast<const SchemaFileLimits *>(user):default_file_limits;
    auto *schema=decode_source(input.bytes,input.size,arena,limits,nullptr,0);
    if(!schema){
        const auto status=assets::asset_allocation_status(arena);
        return {status==assets::ASSET_OK?assets::ASSET_DECODE:status,0};
    }
    *out=schema;return {assets::ASSET_OK,0};
}
const char schema_asset_tag{};
} // namespace

bool schema_file_limits_valid(const SchemaFileLimits &l){
    return l.source_bytes&&l.source_bytes<=max_file_bytes&&l.default_bytes&&l.default_bytes<=max_default_bytes&&l.max_components;
}
SchemaFile *schema_file_decode(const void *source,size_t bytes,const SchemaFileLimits &limits,char *error,size_t capacity){
    return decode_source(source,bytes,nullptr,limits,error,capacity);
}
SchemaFile *schema_file_load(const char *path, char *error, size_t capacity) {
    error_text(error, capacity, 0, "");
    auto *f = static_cast<SchemaFile *>(calloc(1, sizeof(SchemaFile)));
    if (!f)
        return fail(nullptr, error, capacity, 0, "schema allocation failed");
    if (!read_source(path, &f->source))
        return fail(f, error, capacity, 0, "invalid, changed or unreadable schema file");
    return parse_schema_source(f,nullptr,default_file_limits,error,capacity);
}
assets::AssetLoader schema_file_asset_loader(const SchemaFileLimits *limits){
    return {decode_asset,nullptr,nullptr,const_cast<SchemaFileLimits *>(limits),schema_file_asset_tag()};
}
const void *schema_file_asset_tag(){return &schema_asset_tag;}
} // namespace veingine::schema
