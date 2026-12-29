#pragma once
#include "veingine/net/socket.hpp"
#include "veingine/net/tls.hpp"
namespace veingine::net {
struct NetTlsStream;
NetResult tls_stream_create(NetTlsStream **,NetTlsContext *,NetSocket);
void tls_stream_destroy(NetTlsStream *);
bool tls_stream_ready(const NetTlsStream *);
NetResult tls_stream_handshake(NetTlsStream *);
NetResult tls_stream_write(NetTlsStream *,const void *,size_t);
NetResult tls_stream_pump(NetTlsStream *);
NetResult tls_stream_read(NetTlsStream *,void *,size_t,bool drain=false);
NetResult tls_stream_shutdown_write(NetTlsStream *);
}
