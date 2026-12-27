#include "veingine/schema/schema.hpp"
#include "veingine/memory/aligned.hpp"
#include "veingine/schema/asset.hpp"
#include "veingine/schema/registry.hpp"
#include "veingine/assets/file.hpp"
#include "veingine/assets/kinds.hpp"
#include <errno.h>
#include <float.h>
#include <inttypes.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace veingine::schema {
namespace {
// Bounds hostile project input without embedding any project-specific limits.
constexpr SchemaFileLimits default_file_limits{};
constexpr size_t max_file_bytes = default_file_limits.source_bytes;
constexpr size_t max_default_bytes = default_file_limits.default_bytes;
struct Width {
    size_t size, alignment;
};
Width width(const Property &p) {
    if (p.type != PropertyType::text && (p.text_capacity || p.asset_kind))
        return {};
    switch (p.type) {
    case PropertyType::f32:
        return {sizeof(float), alignof(float)};
    case PropertyType::f64:
        return {sizeof(double), alignof(double)};
    case PropertyType::i32:
        return {sizeof(int32_t), alignof(int32_t)};
    case PropertyType::u32:
        return {sizeof(uint32_t), alignof(uint32_t)};
    case PropertyType::i64:
        return {sizeof(int64_t), alignof(int64_t)};
    case PropertyType::u64:
        return {sizeof(uint64_t), alignof(uint64_t)};
    case PropertyType::boolean:
        return {sizeof(bool), alignof(bool)};
    case PropertyType::text:
        return {p.text_capacity, alignof(char)};
    }
    return {};
}
static_assert(sizeof(bool) == 1 && sizeof(float) == 4 && sizeof(double) == 8);
bool digit(char c) { return c >= '0' && c <= '9'; }
bool key_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || digit(c) || c == '_' || c == '-' || c == '.';
}
bool key_valid(const char *s) {
    if (!s || !*s)
        return false;
    for (; *s; ++s)
        if (!key_char(*s))
            return false;
    return true;
}
bool utf8(const char *s, size_t n) {
    const auto *p = reinterpret_cast<const uint8_t *>(s);
    for (size_t i = 0; i < n;) {
        const uint8_t first = p[i++];
        uint32_t cp = first, min = 0;
        unsigned rest = 0;
        if (first < 0x80) {
        } else if (first >= 0xc2 && first <= 0xdf) {
            cp = first & 0x1f;
            min = 0x80;
            rest = 1;
        } else if (first >= 0xe0 && first <= 0xef) {
            cp = first & 0xf;
            min = 0x800;
            rest = 2;
        } else if (first >= 0xf0 && first <= 0xf4) {
            cp = first & 7;
            min = 0x10000;
            rest = 3;
        } else
            return false;
        if (rest > n - i)
            return false;
        for (unsigned j = 0; j < rest; ++j) {
            const uint8_t next = p[i++];
            if ((next & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (next & 0x3f);
        }
        if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) || cp < 0x20 ||
            (cp >= 0x7f && cp <= 0x9f))
            return false;
    }
    return true;
}
bool label_valid(const char *s) { return s && *s && utf8(s, strlen(s)); }
bool decimal(const char *s, bool floating, bool allow_minus, bool *nonzero = nullptr) {
    if (!s || !*s)
        return false;
    if (*s == '+' || (*s == '-' && allow_minus))
        ++s;
    bool digits = false, nz = false;
    while (digit(*s)) {
        digits = true;
        nz |= *s++ != '0';
    }
    if (floating && *s == '.') {
        ++s;
        while (digit(*s)) {
            digits = true;
            nz |= *s++ != '0';
        }
    }
    if (!digits)
        return false;
    if (floating && (*s == 'e' || *s == 'E')) {
        ++s;
        if (*s == '+' || *s == '-')
            ++s;
        if (!digit(*s))
            return false;
        while (digit(*s))
            ++s;
    }
    if (nonzero)
        *nonzero = nz;
    return *s == 0;
}
template <typename T> void store(void *p, T value) { memcpy(p, &value, sizeof(value)); }
template <typename T> T load(const void *p) {
    T v;
    memcpy(&v, p, sizeof(v));
    return v;
}
bool power2(size_t n) { return n && !(n & (n - 1)); }
bool align_size(size_t n, size_t a, size_t *out) {
    if (!power2(a) || n > SIZE_MAX - (a - 1))
        return false;
    *out = (n + a - 1) & ~(a - 1);
    return true;
}
int compare_keys(const void *a, const void *b) {
    return strcmp((*static_cast<const Property *const *>(a))->key,
                  (*static_cast<const Property *const *>(b))->key);
}
int compare_offsets(const void *a, const void *b) {
    size_t x = (*static_cast<const Property *const *>(a))->offset;
    size_t y = (*static_cast<const Property *const *>(b))->offset;
    return x < y ? -1 : x > y;
}
int compare_schemas(const void *a, const void *b) {
    return strcmp((*static_cast<const Schema *const *>(a))->key,
                  (*static_cast<const Schema *const *>(b))->key);
}
bool equal(const char *a, const char *b) { return !strcmp(a, b); }
bool valid_text(const char *text, size_t capacity, size_t *length) {
    const size_t n = strnlen(text, capacity);
    if (n == capacity || !utf8(text, n))
        return false;
    if (length)
        *length = n;
    return true;
}
bool valid_asset_path(const char *text,size_t n) {
    // Reject aliases rather than silently normalizing authored/wire data.
    // The AssetServer separately enforces root confinement and file type.
    if (!n) return true;
    size_t start=0;
    for(size_t i=0;i<=n;++i){
        if(i<n&&(text[i]=='\\'||text[i]==':'))return false;
        if(i==n||text[i]=='/'){
            const size_t len=i-start;
            if(!len||(len==1&&text[start]=='.')||
               (len==2&&text[start]=='.'&&text[start+1]=='.'))return false;
            start=i+1;
        }
    }
    return true;
}
bool valid_property_text(const Property &p,const char *text,size_t *length){
    size_t n{};
    if(!valid_text(text,p.text_capacity,&n)||
       (p.asset_kind&&(!assets::asset_kind_key_valid(p.asset_kind,strlen(p.asset_kind))||!valid_asset_path(text,n))))return false;
    if(length)*length=n;
    return true;
}
bool valid_initial(const Property &p, const void *value) {
    if (!value)
        return true;
    const auto *bytes = static_cast<const uint8_t *>(value) + p.offset;
    switch (p.type) {
    case PropertyType::f32:
        return isfinite(load<float>(bytes));
    case PropertyType::f64:
        return isfinite(load<double>(bytes));
    case PropertyType::boolean:
        return *bytes <= 1;
    case PropertyType::text:
        return valid_property_text(p,reinterpret_cast<const char *>(bytes),nullptr);
    default:
        return true;
    }
}
// A trusted native callback may fail by throwing instead of returning false.
// Contain that failure at the shared validation boundary. This does not
// make arbitrary native code safe, or undo callback side effects.
// Preserve the small exception boundary separately from the hot primitive
// codec. Prevent compilers from cloning EH landing pads into every encoder.
#if defined(__GNUC__) || defined(__clang__)
[[gnu::noinline]]
#elif defined(_MSC_VER)
__declspec(noinline)
#endif
bool invoke_validator(bool (*validate)(const void *),const void *value) noexcept{
    try{return validate(value);}
    catch(...){return false;}
}
inline bool checked_validator(const Schema &s,const void *value) noexcept{
    return !s.validate||invoke_validator(s.validate,value);
}
bool valid_default(const Schema &s){
    if(!s.validate)return true;
    if(s.initial)return checked_validator(s,s.initial);
    if(!s.storage.size)return checked_validator(s,nullptr);
    void *zero=memory::allocate_aligned(s.storage.size,s.storage.alignment);
    if(!zero)return false;
    memset(zero,0,s.storage.size);const bool valid=checked_validator(s,zero);memory::free_aligned(zero);return valid;
}
} // namespace

bool schema_valid(const Schema &s) {
    const auto &d = s.storage;
    if (!s.version || !key_valid(s.key) || !label_valid(s.label) || !power2(d.alignment) ||
        (d.storage != ecs::ECS_ARCHETYPE && d.storage != ecs::ECS_SPARSE) ||
        d.size > SIZE_MAX - (d.alignment - 1) || (!d.size && d.alignment != 1) ||
        (s.initial && (uintptr_t(s.initial)&(d.alignment-1))) ||
        (s.property_count && (!s.properties || !d.size)) || s.property_count > d.size ||
        size_t(s.property_count) > SIZE_MAX / sizeof(const Property *))
        return false;
    if (!s.property_count)
        return !s.initial || checked_validator(s,s.initial);
    auto **indices =
        static_cast<const Property **>(malloc(size_t(s.property_count) * sizeof(const Property *)));
    if (!indices)
        return false;
    bool ok = true;
    for (uint32_t i = 0; i < s.property_count; ++i) {
        const auto &p = s.properties[i];
        const Width w = width(p);
        if (!key_valid(p.key) || !label_valid(p.label) || (p.asset_kind&&!assets::asset_kind_key_valid(p.asset_kind,strlen(p.asset_kind))) || !w.size || p.offset > d.size ||
            w.size > d.size - p.offset || p.offset % w.alignment || d.alignment < w.alignment ||
            !valid_initial(p, s.initial)) {
            ok = false;
            break;
        }
        indices[i] = &p;
    }
    if (ok) {
        qsort(indices, s.property_count, sizeof(*indices), compare_keys);
        for (uint32_t i = 1; i < s.property_count; ++i)
            if (equal(indices[i - 1]->key, indices[i]->key)) {
                ok = false;
                break;
            }
    }
    if (ok) {
        qsort(indices, s.property_count, sizeof(*indices), compare_offsets);
        for (uint32_t i = 1; i < s.property_count; ++i)
            if (indices[i]->offset - indices[i - 1]->offset < width(*indices[i - 1]).size) {
                ok = false;
                break;
            }
    }
    free(indices);
    return ok && (!s.initial || checked_validator(s,s.initial));
}

bool schema_default_valid(const Schema &s){return valid_default(s);}
bool schema_value_valid(const Schema &s,const void *value){
    // Native domain validators may dereference aligned typed storage.
    // Reject invalid caller alignment before exposing bytes to that callback.
    if(!power2(s.storage.alignment)||(s.storage.size&&(!value||(uintptr_t(value)&(s.storage.alignment-1)))))return false;
    for(uint32_t i=0;i<s.property_count;++i)if(!valid_initial(s.properties[i],value))return false;
    return checked_validator(s,value);
}
namespace {
void signature_byte(uint64_t &h,uint8_t v){h=(h^v)*UINT64_C(1099511628211);}
void signature_number(uint64_t &h,uint64_t v){for(unsigned i=0;i<8;++i)signature_byte(h,uint8_t(v>>(i*8)));}
void signature_text(uint64_t &h,const char *s){while(*s)signature_byte(h,uint8_t(*s++));signature_byte(h,0);}
constexpr uint64_t signature_start=UINT64_C(14695981039346656037);
}
uint64_t schema_wire_signature(const Schema &s){
    uint64_t h=signature_start;signature_text(h,s.key);signature_number(h,s.version);signature_number(h,s.property_count);
    for(uint32_t i=0;i<s.property_count;++i){const auto &p=s.properties[i];signature_text(h,p.key);signature_byte(h,uint8_t(p.type));signature_number(h,p.text_capacity);}
    return h;
}
uint64_t schema_set_signature_begin(uint32_t count){uint64_t h=signature_start;signature_number(h,count);return h;}
uint64_t schema_set_signature_add(uint64_t h,const Schema &s){signature_number(h,schema_wire_signature(s));return h;}
bool schema_wire_size(const Schema &s, size_t *out) {
    if (!out || (s.property_count && !s.properties)) return false;
    size_t n = 0;
    for (uint32_t i = 0; i < s.property_count; ++i) {
        const auto &p = s.properties[i];
        const auto w = width(p);
        if (!w.size || p.offset > s.storage.size || w.size > s.storage.size-p.offset || w.size > SIZE_MAX-n) return false;
        n += w.size;
    }
    *out = n;
    return true;
}
namespace {
// Scalar bits are copied through equally wide unsigned values, never through
// a cast of a native field pointer. The canonical stream is little-endian.
uint64_t scalar_bits(const uint8_t *p, size_t n) {
    if (n == 1) return *p;
    if (n == 4) return load<uint32_t>(p);
    return load<uint64_t>(p);
}
void scalar_store(uint8_t *p, size_t n, uint64_t bits) {
    if (n == 1) *p = uint8_t(bits);
    else if (n == 4) store(p, uint32_t(bits));
    else store(p, bits);
}
uint64_t read_scalar(const uint8_t *p, size_t n) {
    uint64_t v=0;
    for (size_t j=0;j<n;++j) v|=uint64_t(p[j])<<(8*j);
    return v;
}
bool wire_field_valid(const Property &p, const uint8_t *wire, size_t n) {
    if (p.type == PropertyType::text) {
        size_t used=0;
        if (n!=p.text_capacity||!valid_property_text(p,reinterpret_cast<const char *>(wire),&used)) return false;
        for (size_t j=used+1;j<n;++j) if (wire[j]) return false;
        return true;
    }
    const uint64_t bits=read_scalar(wire,n);
    switch(p.type) {
    case PropertyType::f32: { const auto v=uint32_t(bits); return isfinite(load<float>(&v)); }
    case PropertyType::f64: return isfinite(load<double>(&bits));
    case PropertyType::boolean: return bits<=1;
    default: return true;
    }
}
}
namespace {
void encode_field(const Property &p,const uint8_t *field,uint8_t *dst,size_t n){
    if(p.type==PropertyType::text){
        const size_t used=strnlen(reinterpret_cast<const char *>(field),n);
        memcpy(dst,field,used);memset(dst+used,0,n-used);
    }else{
        const uint64_t bits=scalar_bits(field,n);
        for(size_t j=0;j<n;++j)dst[j]=uint8_t(bits>>(8*j));
    }
}
bool wire_encode(const Schema &s,size_t expected,const void *value,void *wire,size_t size) {
    if(size!=expected||(size&&(!value||!wire)))return false;
    if(!schema_value_valid(s,value))return false;
    auto *dst=static_cast<uint8_t *>(wire);
    const auto *src=static_cast<const uint8_t *>(value);
    for(uint32_t i=0;i<s.property_count;++i){
        const auto &p=s.properties[i]; const size_t n=width(p).size;
        const auto *field=src+p.offset;
        encode_field(p,field,dst,n);
        dst+=n;
    }
    return true;
}
bool wire_decode(const Schema &s,size_t expected,const void *wire,size_t size,void *value){
    if(size!=expected||(size&&(!wire||!value)))return false;
    const auto *src=static_cast<const uint8_t *>(wire);
    for(uint32_t i=0;i<s.property_count;++i){
        const auto &p=s.properties[i];const size_t n=width(p).size;
        if(!wire_field_valid(p,src,n))return false;
        src+=n;
    }
    src=static_cast<const uint8_t *>(wire);
    auto *dst=static_cast<uint8_t *>(value);
    for(uint32_t i=0;i<s.property_count;++i){
        const auto &p=s.properties[i];const size_t n=width(p).size;
        if(p.type==PropertyType::text)memcpy(dst+p.offset,src,n);
        else scalar_store(dst+p.offset,n,read_scalar(src,n));
        src+=n;
    }
    return true;
}

} // namespace
bool schema_wire_encode(const Schema &s,const void *value,void *wire,size_t size){size_t expected{};return schema_wire_size(s,&expected)&&wire_encode(s,expected,value,wire,size);}
bool schema_wire_decode(const Schema &s,const void *wire,size_t size,void *value){size_t expected{};return schema_wire_size(s,&expected)&&wire_decode(s,expected,wire,size,value);}
bool registry_wire_encode(const RegistryEntry &e,const void *value,void *wire,size_t size){return e.binding.schema&&wire_encode(*e.binding.schema,e.wire_size,value,wire,size);}
bool registry_wire_decode(const RegistryEntry &e,const void *wire,size_t size,void *value){return e.binding.schema&&wire_decode(*e.binding.schema,e.wire_size,wire,size,value);}
bool registry_wire_selected_size(const RegistryEntry &e,const uint32_t *fields,uint32_t count,size_t *out){
    if(!e.binding.schema||!out||!count||!fields||count>e.binding.schema->property_count)return false;
    const auto &s=*e.binding.schema;size_t bytes=0;
    for(uint32_t i=0;i<count;++i){
        if(fields[i]>=s.property_count||(i&&fields[i-1]>=fields[i]))return false;
        const auto n=width(s.properties[fields[i]]).size;
        if(!n||n>SIZE_MAX-bytes)return false;
        bytes+=n;
    }
    *out=bytes;return true;
}
bool registry_wire_selected_encode(const RegistryEntry &e,const uint32_t *fields,uint32_t count,
    const void *value,void *wire,size_t size){
    size_t expected{};
    if(!registry_wire_selected_size(e,fields,count,&expected)||size!=expected||!wire||!value)return false;
    const auto &s=*e.binding.schema;
    if(uintptr_t(value)&(s.storage.alignment-1))return false;
    // A native domain validator may assume all reflected fields are valid.
    // For ordinary schemas only the requested fields are inspected.
    if(s.validate){if(!schema_value_valid(s,value))return false;}
    else for(uint32_t i=0;i<count;++i)if(!valid_initial(s.properties[fields[i]],value))return false;
    auto *dst=static_cast<uint8_t *>(wire);
    const auto *src=static_cast<const uint8_t *>(value);
    for(uint32_t i=0;i<count;++i){
        const auto &p=s.properties[fields[i]];const size_t n=width(p).size;
        encode_field(p,src+p.offset,dst,n);dst+=n;
    }
    return true;
}


bool registry_wire_field_decode(const RegistryEntry &e,uint32_t field,const void *wire,size_t size,
    void *scratch,size_t capacity){
    if(!e.binding.schema||field>=e.binding.schema->property_count||!wire||!scratch)return false;
    const auto &p=e.binding.schema->properties[field];const size_t n=width(p).size;
    if(size!=n||capacity<n||!wire_field_valid(p,static_cast<const uint8_t *>(wire),n))return false;
    if(p.type==PropertyType::text)memcpy(scratch,wire,n);
    else scalar_store(static_cast<uint8_t *>(scratch),n,read_scalar(static_cast<const uint8_t *>(wire),n));
    return true;
}

bool property_number(const Property &p,void *component,double value){
    const auto w=width(p);
    if(!component||!w.size||p.offset>SIZE_MAX-w.size||!isfinite(value))return false;
    auto *dst=static_cast<uint8_t *>(component)+p.offset;
    if(p.type==PropertyType::f32){
        if(fabs(value)>FLT_MAX)return false;
        const float converted=float(value);if(value!=0&&converted==0)return false;
        store(dst,converted);return true;
    }
    if(p.type==PropertyType::f64){store(dst,value);return true;}
    // IEEE binary64 has 53 significant bits; beyond the safe integer range a
    // numeric source cannot distinguish all adjacent integers. Text is exact.
    if(trunc(value)!=value||fabs(value)>9007199254740991.0)return false;
    switch(p.type){
    case PropertyType::i32:if(value<INT32_MIN||value>INT32_MAX)return false;store(dst,int32_t(value));return true;
    case PropertyType::u32:if(value<0||value>UINT32_MAX)return false;store(dst,uint32_t(value));return true;
    case PropertyType::i64:store(dst,int64_t(value));return true;
    case PropertyType::u64:if(value<0)return false;store(dst,uint64_t(value));return true;
    default:return false;
    }
}
bool property_asset_path_valid(const Property &p,const char *path){
    return p.type==PropertyType::text&&p.asset_kind&&p.text_capacity&&path&&valid_property_text(p,path,nullptr);
}
bool property_parse(const Property &p, void *component, const char *text) {
    const Width w = width(p);
    if (!component || !text || !w.size || p.offset > SIZE_MAX - w.size)
        return false;
    auto *dst = static_cast<uint8_t *>(component) + p.offset;
    switch (p.type) {
    case PropertyType::text: {
        size_t n{};
        if (!valid_property_text(p,text,&n))
            return false;
        memmove(dst, text, n);
        memset(dst + n, 0, p.text_capacity - n);
        return true;
    }
    case PropertyType::boolean:
        if (equal(text, "true"))
            store(dst, true);
        else if (equal(text, "false"))
            store(dst, false);
        else
            return false;
        return true;
    case PropertyType::i32:
    case PropertyType::i64: {
        if (!decimal(text, false, true))
            return false;
        errno = 0;
        const intmax_t v = strtoimax(text, nullptr, 10);
        if (errno || v < INT64_MIN || v > INT64_MAX)
            return false;
        if (p.type == PropertyType::i32) {
            if (v < INT32_MIN || v > INT32_MAX)
                return false;
            store(dst, int32_t(v));
        } else
            store(dst, int64_t(v));
        return true;
    }
    case PropertyType::u32:
    case PropertyType::u64: {
        if (!decimal(text, false, false))
            return false;
        errno = 0;
        const uintmax_t v = strtoumax(text, nullptr, 10);
        if (errno || v > UINT64_MAX)
            return false;
        if (p.type == PropertyType::u32) {
            if (v > UINT32_MAX)
                return false;
            store(dst, uint32_t(v));
        } else
            store(dst, uint64_t(v));
        return true;
    }
    case PropertyType::f32:
    case PropertyType::f64: {
        bool nonzero = false;
        if (!decimal(text, true, true, &nonzero))
            return false;
        locale_t locale = newlocale(LC_NUMERIC_MASK, "C", nullptr);
        if (!locale)
            return false;
        const bool single = p.type == PropertyType::f32;
        // Parse directly into target precision: no double-rounding via f64.
        errno = 0;
        double v = single ? double(strtof_l(text, nullptr, locale)) : strtod_l(text, nullptr, locale);
        const int parse_error = errno;
        freelocale(locale);
        // Directed floating rounding may saturate at the finite maximum on
        // overflow, so inspect ERANGE as well as finiteness. Keep subnormals.
        if (!isfinite(v) || (v == 0 && nonzero) ||
            (parse_error == ERANGE && fabs(v) >= (single ? double(FLT_MAX) : DBL_MAX)))
            return false;
        if (single)
            store(dst, float(v));
        else
            store(dst, v);
        return true;
    }
    }
    return false;
}

bool property_format(const Property &p, const void *component, char *out, size_t capacity) {
    const Width w = width(p);
    if (!component || !out || !capacity || !w.size || p.offset > SIZE_MAX - w.size)
        return false;
    const auto *src = static_cast<const uint8_t *>(component) + p.offset;
    const char *s = nullptr;
    size_t n = 0;
    char buffer[128];
    int written = -1;
    switch (p.type) {
    case PropertyType::text:
        s = reinterpret_cast<const char *>(src);
        if (!valid_property_text(p,s,&n))
            return false;
        break;
    case PropertyType::boolean:
        if (*src > 1)
            return false;
        s = *src ? "true" : "false";
        n = strlen(s);
        break;
    case PropertyType::i32:
        written = snprintf(buffer, sizeof(buffer), "%" PRId32, load<int32_t>(src));
        break;
    case PropertyType::u32:
        written = snprintf(buffer, sizeof(buffer), "%" PRIu32, load<uint32_t>(src));
        break;
    case PropertyType::i64:
        written = snprintf(buffer, sizeof(buffer), "%" PRId64, load<int64_t>(src));
        break;
    case PropertyType::u64:
        written = snprintf(buffer, sizeof(buffer), "%" PRIu64, load<uint64_t>(src));
        break;
    case PropertyType::f32:
    case PropertyType::f64: {
        const bool single = p.type == PropertyType::f32;
        const double v = single ? double(load<float>(src)) : load<double>(src);
        if (!isfinite(v))
            return false;
        locale_t locale = newlocale(LC_NUMERIC_MASK, "C", nullptr);
        if (!locale)
            return false;
        locale_t previous = uselocale(locale);
        if (!previous) {
            freelocale(locale);
            return false;
        }
        written = snprintf(buffer, sizeof(buffer), "%.*g", single ? FLT_DECIMAL_DIG : DBL_DECIMAL_DIG, v);
        uselocale(previous);
        freelocale(locale);
        break;
    }
    }
    if (!s) {
        if (written < 0 || size_t(written) >= sizeof(buffer))
            return false;
        s = buffer;
        n = size_t(written);
    }
    if (n >= capacity)
        return false;
    memmove(out, s, n + 1);
    return true;
}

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
    struct stat before{}, after{};
    bool ok = fstat(fd, &before) == 0 && S_ISREG(before.st_mode) && before.st_size > 0 &&
              uintmax_t(before.st_size) <= max_file_bytes;
    size_t n = ok ? size_t(before.st_size) : 0;
    auto *buf = ok ? static_cast<char *>(malloc(n + 1)) : nullptr;
    ok = buf != nullptr;
    size_t pos = 0;
    while (ok && pos < n) {
        const ssize_t got = read(fd, buf + pos, n - pos);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0) {
            ok = false;
            break;
        }
        pos += size_t(got);
    }
    if (ok)
        ok = fstat(fd, &after) == 0 && before.st_size == after.st_size &&
             before.st_mtim.tv_sec == after.st_mtim.tv_sec &&
             before.st_mtim.tv_nsec == after.st_mtim.tv_nsec &&
             before.st_ctim.tv_sec == after.st_ctim.tv_sec &&
             before.st_ctim.tv_nsec == after.st_ctim.tv_nsec && !memchr(buf, 0, n);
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
