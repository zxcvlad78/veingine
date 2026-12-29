#include "socket_internal.hpp"
#include "socket_address_internal.hpp"
#include <windows.h>
#include <errno.h>
#include <stdlib.h>

namespace veingine::net {
using detail::result;
using detail::valid_address;
using detail::native_address;
using detail::socket_io_limit;

namespace {
NetResult failed(int error){
    if(error==WSAEWOULDBLOCK||error==WSAEINPROGRESS||error==WSAEALREADY||error==WSAEINTR)
        return result(net_would_block,0,error);
    if(error==WSAECONNRESET||error==WSAECONNABORTED||error==WSAENOTCONN||error==WSAESHUTDOWN)
        return result(net_closed,0,error);
    return result(net_system_error,0,error);
}
bool owned(NetSocket socket){return net_socket_assigned(socket)&&socket.runtime_owned;}
bool empty(NetSocket *socket){return socket&&!net_socket_assigned(*socket)&&!socket->runtime_owned;}
void release_runtime(){
    // A successful acquisition is always paired. Failure means the
    // documented lifetime invariant has been violated; never silently
    // retain a second untracked reference.
    if(WSACleanup()!=0)abort();
}
NetResult acquire_runtime(){
    WSADATA data{};
    constexpr WORD requested=MAKEWORD(2,2);
    const int error=WSAStartup(requested,&data);
    if(error)return result(net_system_error,0,error);
    if(data.wVersion!=requested){release_runtime();return result(net_system_error,0,WSAVERNOTSUPPORTED);}
    return result(net_ok);
}
void close_handle(SOCKET socket){
    // Engine-owned sockets never enable a positive linger timeout;
    // no overlapped I/O is posted. External raw mutation is unsupported.
    if(closesocket(socket)!=0)abort();
}
NetResult nonblocking(SOCKET socket){
    u_long enabled=1;
    return ioctlsocket(socket,FIONBIO,&enabled)==0?result(net_ok):failed(WSAGetLastError());
}
NetResult verify_no_inherit(SOCKET socket){
    DWORD flags{};
    // Fail closed rather than publish an inheritable descriptor. Creation
    // uses WSA_FLAG_NO_HANDLE_INHERIT; accepted handles are verified too.
    if(!GetHandleInformation(reinterpret_cast<HANDLE>(socket),&flags))
        return result(net_system_error,0,int(GetLastError()));
    if(flags&HANDLE_FLAG_INHERIT)return result(net_system_error,0,ERROR_ACCESS_DENIED);
    return result(net_ok);
}
NetResult stream_options(SOCKET socket){
    const linger disabled{0,0};
    if(setsockopt(socket,SOL_SOCKET,SO_LINGER,reinterpret_cast<const char *>(&disabled),sizeof(disabled))!=0)
        return failed(WSAGetLastError());
    return result(net_ok);
}
NetResult prepare_handle(SOCKET socket,bool stream,bool accepted=false){
    // accept has no NO_HANDLE_INHERIT argument. Clear the flag before
    // publishing the accepted handle, then verify. Host process creation
    // must use explicit handle allowlists rather than inherit all handles.
    if(accepted&&!SetHandleInformation(reinterpret_cast<HANDLE>(socket),HANDLE_FLAG_INHERIT,0))
        return result(net_system_error,0,int(GetLastError()));
    auto r=verify_no_inherit(socket);if(r.status!=net_ok)return r;
    r=nonblocking(socket);if(r.status!=net_ok)return r;
    return stream?stream_options(socket):result(net_ok);
}
NetResult open_socket(NetSocket *out,const NetAddress *address,int type){
    if(!empty(out)||!valid_address(address))return result(net_invalid);
    auto r=acquire_runtime();if(r.status!=net_ok)return r;
    const SOCKET fd=WSASocketW(address->storage.ss_family,type,type==SOCK_STREAM?IPPROTO_TCP:IPPROTO_UDP,
                                 nullptr,0,WSA_FLAG_NO_HANDLE_INHERIT);
    if(fd==INVALID_SOCKET){r=failed(WSAGetLastError());release_runtime();return r;}
    r=prepare_handle(fd,type==SOCK_STREAM);
    if(r.status!=net_ok){close_handle(fd);release_runtime();return r;}
    *out={fd,true};return result(net_ok);
}
NetResult bind_socket(NetSocket *out,const NetAddress *local,int type){
    auto r=open_socket(out,local,type);if(r.status!=net_ok)return r;
    const BOOL exclusive=TRUE;
    if(setsockopt(out->fd,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char *>(&exclusive),sizeof(exclusive))!=0||
       bind(out->fd,native_address(local),local->size)!=0){
        r=failed(WSAGetLastError());net_close(out);
    }
    return r;
}
}
NetResult net_local_address(NetSocket socket,NetAddress *out){
    if(!owned(socket)||!out)return result(net_invalid);
    NetAddress address{};address.size=sizeof(address.storage);
    if(getsockname(socket.fd,reinterpret_cast<sockaddr *>(&address.storage),&address.size)!=0)
        return failed(WSAGetLastError());
    *out=address;return result(net_ok);
}
void net_close(NetSocket *socket){
    if(!socket)return;
    if(owned(*socket)){close_handle(socket->fd);release_runtime();}
    *socket={};
}
NetResult net_udp_open(NetSocket *out,const NetAddress *local){return bind_socket(out,local,SOCK_DGRAM);}
NetResult net_udp_send(NetSocket socket,const NetAddress *destination,const void *data,size_t size){
    if(!owned(socket)||!valid_address(destination)||(!data&&size)||size>socket_io_limit)return result(net_invalid);
    const char empty_data{};
    const int count=sendto(socket.fd,data?static_cast<const char *>(data):&empty_data,int(size),0,
                           native_address(destination),destination->size);
    return count<0?failed(WSAGetLastError()):result(net_ok,size_t(count));
}
NetResult net_udp_receive(NetSocket socket,NetAddress *source,void *data,size_t capacity){
    if(!owned(socket)||(!data&&capacity)||capacity>socket_io_limit)return result(net_invalid);
    NetAddress address{};address.size=sizeof(address.storage);
    char empty_data{};
    const int count=recvfrom(socket.fd,data?static_cast<char *>(data):&empty_data,int(capacity),0,
                             reinterpret_cast<sockaddr *>(&address.storage),&address.size);
    if(count<0){
        const int error=WSAGetLastError();
        // Winsock UDP truncation fills the entire supplied buffer and
        // discards the suffix. Only publish a complete source address.
        if(error!=WSAEMSGSIZE)return failed(error);
        if(source){if(!valid_address(&address))return result(net_system_error,0,error);*source=address;}
        return result(net_truncated,capacity);
    }
    if(source){if(!valid_address(&address))return result(net_system_error,0,WSAEFAULT);*source=address;}
    return result(net_ok,size_t(count));
}
NetResult net_tcp_listen(NetSocket *out,const NetAddress *local,int backlog){
    if(backlog<=0)return result(net_invalid);
    auto r=bind_socket(out,local,SOCK_STREAM);if(r.status!=net_ok)return r;
    if(listen(out->fd,backlog)!=0){r=failed(WSAGetLastError());net_close(out);}
    return r;
}
NetResult net_tcp_connect(NetSocket *out,const NetAddress *remote){
    auto r=open_socket(out,remote,SOCK_STREAM);if(r.status!=net_ok)return r;
    if(connect(out->fd,native_address(remote),remote->size)==0)return result(net_ok);
    r=failed(WSAGetLastError());if(r.status!=net_would_block)net_close(out);
    return r;
}
NetResult net_tcp_finish_connect(NetSocket socket){
    if(!owned(socket))return result(net_invalid);
    unsigned events{};
    auto r=net_poll(socket,net_writable,0,&events);
    if(r.status!=net_ok)return r;
    if(!events)return result(net_would_block);
    int error{},size=sizeof(error);
    if(getsockopt(socket.fd,SOL_SOCKET,SO_ERROR,reinterpret_cast<char *>(&error),&size)!=0)
        return failed(WSAGetLastError());
    if(error)return failed(error);
    sockaddr_storage remote{};int remote_size=sizeof(remote);
    if(getpeername(socket.fd,reinterpret_cast<sockaddr *>(&remote),&remote_size)!=0)
        return failed(WSAGetLastError());
    return result(net_ok);
}
NetResult net_tcp_accept(NetSocket listener,NetSocket *out,NetAddress *remote){
    if(!owned(listener)||!empty(out))return result(net_invalid);
    NetAddress address{};address.size=sizeof(address.storage);
    const SOCKET fd=accept(listener.fd,reinterpret_cast<sockaddr *>(&address.storage),&address.size);
    if(fd==INVALID_SOCKET)return failed(WSAGetLastError());
    // The listener's reference remains live until a child has acquired its
    // own runtime lease. Would-block polls do not acquire a reference.
    auto r=prepare_handle(fd,true,true);
    if(r.status!=net_ok){close_handle(fd);return r;}
    r=acquire_runtime();
    if(r.status!=net_ok){close_handle(fd);return r;}
    *out={fd,true};if(remote)*remote=address;
    return result(net_ok);
}
NetResult net_tcp_send(NetSocket socket,const void *data,size_t size){
    if(!owned(socket)||(!data&&size)||size>socket_io_limit)return result(net_invalid);
    if(!size)return result(net_ok);
    const int count=send(socket.fd,static_cast<const char *>(data),int(size),0);
    return count<0?failed(WSAGetLastError()):!count?result(net_closed):result(net_ok,size_t(count));
}
NetResult net_tcp_shutdown_write(NetSocket socket){
    if(!owned(socket))return result(net_invalid);
    return shutdown(socket.fd,SD_SEND)!=0?failed(WSAGetLastError()):result(net_ok);
}
NetResult net_tcp_receive(NetSocket socket,void *data,size_t capacity){
    if(!owned(socket)||!data||!capacity||capacity>socket_io_limit)return result(net_invalid);
    const int count=recv(socket.fd,static_cast<char *>(data),int(capacity),0);
    return count<0?failed(WSAGetLastError()):!count?result(net_closed):result(net_ok,size_t(count));
}
NetResult net_poll(NetSocket socket,unsigned interests,int timeout_ms,unsigned *events){
    if(!events)return result(net_invalid);
    *events=0;
    if(!owned(socket)||timeout_ms< -1||(interests&~(net_readable|net_writable)))return result(net_invalid);
    WSAPOLLFD fd{socket.fd,0,0};
    if(interests&net_readable)fd.events|=POLLRDNORM;
    if(interests&net_writable)fd.events|=POLLWRNORM;
    if(WSAPoll(&fd,1,timeout_ms)==SOCKET_ERROR)return failed(WSAGetLastError());
    if(fd.revents&POLLRDNORM)*events|=net_readable;
    if(fd.revents&POLLWRNORM)*events|=net_writable;
    if(fd.revents&POLLHUP)*events|=net_hangup;
    if(fd.revents&(POLLERR|POLLNVAL))*events|=net_error;
    return result(net_ok);
}
bool net_tcp_admission_retryable(NetSocket,NetResult r){
    if(r.status!=net_system_error&&r.status!=net_closed)return false;
    switch(r.error){
    case ENOMEM:case WSAEMFILE:case WSAENOBUFS:case WSAEPROCLIM:case WSAECONNABORTED:case WSAECONNRESET:
        return true;
    default:return false;
    }
}
namespace detail {
NetResult validate_peer_socket(NetSocket socket){
    if(!owned(socket))return result(net_invalid);
    WSAPROTOCOL_INFOW info{};int size=sizeof(info);
    if(getsockopt(socket.fd,SOL_SOCKET,SO_PROTOCOL_INFOW,reinterpret_cast<char *>(&info),&size)!=0)
        return failed(WSAGetLastError());
    if(size!=int(sizeof(info))||info.iProtocol!=IPPROTO_TCP||info.iSocketType!=SOCK_STREAM)return result(net_invalid);
    int listening{};size=sizeof(listening);
    if(getsockopt(socket.fd,SOL_SOCKET,SO_ACCEPTCONN,reinterpret_cast<char *>(&listening),&size)!=0)
        return failed(WSAGetLastError());
    if(listening)return result(net_invalid);
    // FIONBIO is a setter, not a query on Winsock. Only engine-created
    // handles can reach this point; reassert the guaranteed mode.
    return nonblocking(socket.fd);
}
NetResult peer_socket_close_on_exec(NetSocket socket){
    return owned(socket)?verify_no_inherit(socket.fd):result(net_invalid);
}
NetResult tcp_send_pair(NetSocket socket,uint8_t *first,size_t first_size,uint8_t *second,size_t second_size){
    if(!owned(socket)||first_size>socket_io_limit||second_size>socket_io_limit-first_size)return result(net_invalid);
    WSABUF buffers[2]{{ULONG(first_size),reinterpret_cast<char *>(first)},
                      {ULONG(second_size),reinterpret_cast<char *>(second)}};
    DWORD count{};
    if(WSASend(socket.fd,buffers,2,&count,0,nullptr,nullptr)!=0)return failed(WSAGetLastError());
    return count?result(net_ok,size_t(count)):result(net_closed);
}
}
}
