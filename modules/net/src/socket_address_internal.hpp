#pragma once
#include "veingine/net/socket.hpp"
#if defined(_WIN32)
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#endif
namespace veingine::net::detail {
inline bool valid_address(const NetAddress *address) {
#if defined(__APPLE__)
    if (!address || size_t(address->storage.ss_len) != size_t(address->size))
        return false;
#endif
    return address && ((address->storage.ss_family == AF_INET && size_t(address->size) == sizeof(sockaddr_in)) ||
                       (address->storage.ss_family == AF_INET6 && size_t(address->size) == sizeof(sockaddr_in6)));
}

inline const sockaddr *native_address(const NetAddress *address) {
    return reinterpret_cast<const sockaddr *>(&address->storage);
}
} // namespace veingine::net::detail
