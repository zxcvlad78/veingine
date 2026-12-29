#pragma once
#include <float.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
namespace veingine::assets {
// Shared CRC32C for accidental corruption detection, not authenticity.
uint32_t crc32c(const void *,size_t);
// Caller validates remaining length. Native resource formats are explicitly LE,
// not host structs or pointer serialization.
inline uint16_t read_u16_le(const uint8_t *p) {
    return uint16_t(uint16_t(p[0]) | (uint16_t(p[1]) << 8));
}
inline void write_u16_le(uint8_t *p,uint16_t value) {
    p[0]=uint8_t(value);p[1]=uint8_t(value>>8);
}
inline uint32_t read_u32_le(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline void write_u32_le(uint8_t *p, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i)
        p[i] = uint8_t(v >> (i * 8));
}
inline float read_f32_le(const uint8_t *p) {
    static_assert(sizeof(float) == sizeof(uint32_t) && FLT_RADIX == 2 && FLT_MANT_DIG == 24 &&
                  FLT_MAX_EXP == 128);
    uint32_t bits = read_u32_le(p);
    float value{};
    memcpy(&value, &bits, sizeof(value));
    return value;
}
inline void write_f32_le(uint8_t *p, float value) {
    static_assert(sizeof(float) == sizeof(uint32_t) && FLT_RADIX == 2 && FLT_MANT_DIG == 24 &&
                  FLT_MAX_EXP == 128);
    uint32_t bits{};
    memcpy(&bits, &value, sizeof(value));
    write_u32_le(p, bits);
}
} // namespace veingine::assets
