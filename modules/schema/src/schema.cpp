#include "schema_detail.hpp"
#include "veingine/algorithm/utf8.hpp"
#include "veingine/schema/schema.hpp"
#include "veingine/memory/aligned.hpp"
#include "veingine/schema/registry.hpp"
#include "veingine/assets/kinds.hpp"
#include <errno.h>
#include <float.h>
#include <inttypes.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::schema {
using detail::Width;
using detail::width;
using detail::key_valid;
using detail::decimal;
using detail::power2;
using detail::equal;
namespace {
bool utf8(const char *s, size_t n) {
    for (size_t i = 0; i < n;) {
        const auto first = static_cast<uint8_t>(s[i]);
        if (first < 0x80) {
            if (first < 0x20 || first == 0x7f)
                return false;
            ++i;
            continue;
        }
        const auto scalar = algorithm::utf8_scalar(s + i, n - i);
        if (!scalar.width || scalar.value <= 0x9f)
            return false;
        i += scalar.width;
    }
    return true;
}
bool label_valid(const char *s) { return s && *s && utf8(s, strlen(s)); }
template <typename T> void store(void *p, T value) { memcpy(p, &value, sizeof(value)); }
template <typename T> T load(const void *p) {
    T v;
    memcpy(&v, p, sizeof(v));
    return v;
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

} // namespace veingine::schema
