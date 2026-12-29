#include "socket_address_internal.hpp"
#include "socket_internal.hpp"
#if !defined(_WIN32)
#include <arpa/inet.h>
#endif
#include <string.h>

namespace veingine::net {
using detail::result;
using detail::valid_address;

NetResult net_address(NetAddress *out, const char *ip, uint16_t port) {
    if (!out || !ip)
        return result(net_invalid);
    NetAddress address{};
    sockaddr_in v4{};
    v4.sin_family = AF_INET;
#if defined(__APPLE__)
    v4.sin_len = sizeof(v4);
#endif
    v4.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &v4.sin_addr) == 1) {
        memcpy(&address.storage, &v4, sizeof(v4));
        address.size = sizeof(v4);
        *out = address;
        return result(net_ok);
    }
    sockaddr_in6 v6{};
    v6.sin6_family = AF_INET6;
#if defined(__APPLE__)
    v6.sin6_len = sizeof(v6);
#endif
    v6.sin6_port = htons(port);
    if (inet_pton(AF_INET6, ip, &v6.sin6_addr) == 1) {
        memcpy(&address.storage, &v6, sizeof(v6));
        address.size = sizeof(v6);
        *out = address;
        return result(net_ok);
    }
    return result(net_invalid);
}

NetResult net_tcp_endpoint(NetAddress *out,const char *host,uint16_t port,bool listener){
    if(!out||!host||(!listener&&!port))return result(net_invalid);
    NetAddress address{};
    if(net_address(&address,!strcmp(host,"localhost")?loopback_ipv4:host,port).status!=net_ok)return result(net_invalid);
    if(address.storage.ss_family==AF_INET){
        sockaddr_in ip{};memcpy(&ip,&address.storage,sizeof(ip));
        const uint32_t v=ntohl(ip.sin_addr.s_addr);
        if((!listener&&!v)||v==UINT32_MAX||(v>>28)==0xe)return result(net_invalid);
    }else{
        sockaddr_in6 ip{};memcpy(&ip,&address.storage,sizeof(ip));
        if((!listener&&IN6_IS_ADDR_UNSPECIFIED(&ip.sin6_addr))||IN6_IS_ADDR_MULTICAST(&ip.sin6_addr)||
           IN6_IS_ADDR_V4MAPPED(&ip.sin6_addr)||IN6_IS_ADDR_LINKLOCAL(&ip.sin6_addr))return result(net_invalid);
    }
    *out=address;return result(net_ok);
}
bool net_address_is_loopback(const NetAddress *address){
    if(!valid_address(address))return false;
    if(address->storage.ss_family==AF_INET){
        sockaddr_in ip{};memcpy(&ip,&address->storage,sizeof(ip));
        return (ntohl(ip.sin_addr.s_addr)>>24)==127;
    }
    sockaddr_in6 ip{};memcpy(&ip,&address->storage,sizeof(ip));
    return IN6_IS_ADDR_LOOPBACK(&ip.sin6_addr);
}

uint16_t net_port(const NetAddress *address) {
    if (!valid_address(address))
        return 0;
    if (address->storage.ss_family == AF_INET) {
        sockaddr_in v4{};
        memcpy(&v4, &address->storage, sizeof(v4));
        return ntohs(v4.sin_port);
    }
    sockaddr_in6 v6{};
    memcpy(&v6, &address->storage, sizeof(v6));
    return ntohs(v6.sin6_port);
}

} // namespace veingine::net
