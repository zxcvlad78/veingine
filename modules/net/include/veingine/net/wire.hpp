#pragma once
#include <stdint.h>

namespace veingine::net {
// Fixed-width network order fields. Caller supplies two/four accessible
// bytes; no alignment, host byte order, or native socket dependency.
inline constexpr uint16_t wire_read_u16_be(const uint8_t *p){
    return uint16_t((uint16_t(p[0])<<8)|uint16_t(p[1]));
}
inline constexpr uint32_t wire_read_u32_be(const uint8_t *p){
    return (uint32_t(p[0])<<24)|(uint32_t(p[1])<<16)|(uint32_t(p[2])<<8)|uint32_t(p[3]);
}
inline constexpr void wire_write_u16_be(uint8_t *p,uint16_t value){
    p[0]=uint8_t(value>>8);p[1]=uint8_t(value);
}
inline constexpr void wire_write_u32_be(uint8_t *p,uint32_t value){
    p[0]=uint8_t(value>>24);p[1]=uint8_t(value>>16);p[2]=uint8_t(value>>8);p[3]=uint8_t(value);
}
} // namespace veingine::net
