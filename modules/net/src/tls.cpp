// Darwin's public C11 Annex K declaration must be requested before headers.
#if defined(__APPLE__) && !defined(__STDC_WANT_LIB_EXT1__)
#define __STDC_WANT_LIB_EXT1__ 1
#endif
#include "tls_internal.hpp"
#include "socket_internal.hpp"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32) && !VEINGINE_NET_TLS
#include <windows.h>
#endif

#if VEINGINE_NET_TLS
#include "veingine/threading/atomic.hpp"
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/ssl3.h>
#include <openssl/x509v3.h>

namespace veingine::net {
struct NetTlsContext {
    SSL_CTX *provider;
    char *expected_name;
    uint64_t refs;
    NetTlsRole role;
    bool numeric_ip;
};
struct NetTlsStream {
    NetTlsContext *context;
    SSL *provider;
    BIO *network; // other end of the provider-owned bounded BIO pair
    NetSocket socket;
    const void *pending_write;
    size_t pending_write_size;
    void *pending_read;
    size_t pending_read_size;
    bool ready,raw_eof,write_wants_write,read_wants_write,shutdown_wants_write,shutdown_sent;
};
namespace {
using detail::result;
// Two bounded provider-owned ciphertext rings; framing still lives only in
// NetPeer. The socket pump never invokes TLS I/O and can progress independently
// if SSL_write requires an exact retry. Reserving one full outbound pair for
// each record avoids a mutual full-duplex SSL_write WANT_WRITE deadlock.
constexpr size_t record_wire=SSL3_RT_MAX_TLS13_ENCRYPTED_LENGTH+SSL3_RT_HEADER_LENGTH;
constexpr size_t cipher_capacity=2*record_wire;
int no_password(char *,int,int,void *){return 0;} // no terminal prompt or stored password
NetResult pump(NetTlsStream *s){
    if(!s||!s->network)return result(net_invalid);
    for(;;){
        char *data{};const int n=BIO_nread0(s->network,&data);
        if(n<=0)break;
        const auto r=net_tcp_send(s->socket,data,size_t(n));
        if(r.status==net_would_block)break;
        if(r.status!=net_ok)return result(net_system_error,0,r.error?r.error:EPIPE);
        if(!r.bytes||BIO_nread(s->network,&data,int(r.bytes))!=int(r.bytes))return result(net_tls_error);
    }
    while(!s->raw_eof){
        char *data{};const int n=BIO_nwrite0(s->network,&data);
        if(n<=0)break;
        const auto r=net_tcp_receive(s->socket,data,size_t(n));
        if(r.status==net_would_block)break;
        if(r.status==net_closed&&!r.error){
            s->raw_eof=true;
            if(BIO_shutdown_wr(s->network)!=1)return result(net_tls_error);
            break;
        }
        if(r.status!=net_ok)return result(net_system_error,0,r.error?r.error:ECONNRESET);
        if(!r.bytes||BIO_nwrite(s->network,&data,int(r.bytes))!=int(r.bytes))return result(net_tls_error);
    }
    return result(BIO_ctrl_pending(s->network)?net_would_block:net_ok);
}
NetTlsContext *context(NetTlsRole role){
    auto *c=static_cast<NetTlsContext *>(calloc(1,sizeof(NetTlsContext)));if(!c)return nullptr;
    c->refs=1;c->role=role;
    c->provider=SSL_CTX_new(role==NetTlsRole::server?TLS_server_method():TLS_client_method());
    if(!c->provider||!SSL_CTX_set_min_proto_version(c->provider,TLS1_3_VERSION)||
       !SSL_CTX_set_max_proto_version(c->provider,TLS1_3_VERSION)||
       !SSL_CTX_set_max_early_data(c->provider,0)){
        net_tls_context_release(c);return nullptr;
    }
    SSL_CTX_set_options(c->provider,SSL_OP_NO_RENEGOTIATION|SSL_OP_NO_COMPRESSION);
    SSL_CTX_set_session_cache_mode(c->provider,SSL_SESS_CACHE_OFF);
    if(role==NetTlsRole::server&&!SSL_CTX_set_num_tickets(c->provider,0)){net_tls_context_release(c);return nullptr;}
    return c;
}
bool expected_name(const char *name,bool *ip){
    if(!name||!*name||!ip)return false;
    NetAddress numeric{};
    *ip=net_address(&numeric,name,0).status==net_ok;
    if(*ip)return true;
    // DNS reference names are ASCII; callers use IDNA A-labels. A client
    // reference is not a wildcard or URL. DNS SAN is required below.
    const size_t n=strnlen(name,254);if(!n||n>253)return false;
    for(size_t i=0;i<n;++i){const char c=name[i];if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||
        (c>='0'&&c<='9')||c=='-'||c=='.'))return false;}
    return true;
}
NetResult ssl_result(NetTlsStream *s,int kind,int saved_errno,bool verify){
    if(kind==SSL_ERROR_WANT_READ||kind==SSL_ERROR_WANT_WRITE)return result(net_would_block);
    if(kind==SSL_ERROR_ZERO_RETURN)return result(net_closed);
    if(verify&&s->context->role==NetTlsRole::client){
        const long checked=SSL_get_verify_result(s->provider);
        if(checked!=X509_V_OK)return result(net_tls_verify_failed,0,int(checked));
    }
    if(kind==SSL_ERROR_SYSCALL&&saved_errno)return result(net_system_error,0,saved_errno);
    // Unexpected raw EOF without TLS close_notify is not graceful. Do not
    // enable SSL_OP_IGNORE_UNEXPECTED_EOF.
    return result(net_tls_error);
}
}
bool net_tls_available(){return true;}
void net_secure_clear(void *bytes,size_t size){if(bytes&&size)OPENSSL_cleanse(bytes,size);}
NetTlsContext *net_tls_server_context(const char *chain,const char *key){
    if(!chain||!*chain||!key||!*key)return nullptr;
    auto *c=context(NetTlsRole::server);if(!c)return nullptr;
    SSL_CTX_set_default_passwd_cb(c->provider,no_password);
    if(SSL_CTX_use_certificate_chain_file(c->provider,chain)!=1||
       SSL_CTX_use_PrivateKey_file(c->provider,key,SSL_FILETYPE_PEM)!=1||
       SSL_CTX_check_private_key(c->provider)!=1){net_tls_context_release(c);return nullptr;}
    // This layer authenticates servers only. Player identity/admission is a
    // separate future policy; never treat a TLS connection as a player.
    SSL_CTX_set_verify(c->provider,SSL_VERIFY_NONE,nullptr);
    return c;
}
NetTlsContext *net_tls_client_context(const char *trust,const char *name){
    bool ip{};if(!trust||!*trust||!expected_name(name,&ip))return nullptr;
    auto *c=context(NetTlsRole::client);if(!c)return nullptr;
    c->expected_name=strdup(name);c->numeric_ip=ip;
    if(!c->expected_name||SSL_CTX_load_verify_locations(c->provider,trust,nullptr)!=1){net_tls_context_release(c);return nullptr;}
    SSL_CTX_set_verify(c->provider,SSL_VERIFY_PEER,nullptr);return c;
}
bool net_tls_context_retain(NetTlsContext *c){
    if(!c)return false;
    uint64_t n=threading::atomic_load_relaxed(c->refs);
    while(n&&n!=UINT64_MAX)if(threading::atomic_compare_exchange_relaxed(c->refs,n,n+1))return true;
    return false;
}
void net_tls_context_release(NetTlsContext *c){
    if(!c)return;
    if(threading::atomic_sub_fetch_acq_rel(c->refs,1))return;
    SSL_CTX_free(c->provider);free(c->expected_name);free(c);
}
bool net_security_valid(NetSecurity security,NetTlsRole role){
    if(security.mode==NetSecurityMode::plaintext)return !security.context;
    return security.mode==NetSecurityMode::tls&&security.context&&security.context->role==role;
}
NetResult tls_stream_create(NetTlsStream **out,NetTlsContext *c,NetSocket socket){
    if(!out||*out||!c||!net_socket_assigned(socket))return result(net_invalid);
    auto *s=static_cast<NetTlsStream *>(calloc(1,sizeof(NetTlsStream)));if(!s)return result(net_system_error,0,ENOMEM);
    if(!net_tls_context_retain(c)){free(s);return result(net_invalid);}
    s->context=c;s->socket=socket;s->provider=SSL_new(c->provider);
    BIO *bio{};
    if(!s->provider||BIO_new_bio_pair(&bio,cipher_capacity,&s->network,cipher_capacity)!=1){
        BIO_free(bio);tls_stream_destroy(s);return result(net_system_error,0,ENOMEM);
    }
    SSL_set_bio(s->provider,bio,bio); // provider end, ownership transferred
    SSL_set_mode(s->provider,SSL_MODE_ENABLE_PARTIAL_WRITE);
    if(c->role==NetTlsRole::server)SSL_set_accept_state(s->provider);
    else {
        SSL_set_connect_state(s->provider);
        SSL_set_hostflags(s->provider,X509_CHECK_FLAG_NEVER_CHECK_SUBJECT|X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
        if(c->numeric_ip){
            if(X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(s->provider),c->expected_name)!=1){
                tls_stream_destroy(s);return result(net_tls_error);
            }
        }else {
            // OpenSSL 4 separates DNS and IP reference identifiers; 3.x
            // provides the equivalent host setter. Both verify DNS SANs
            // with the same strict flags above, independently of SNI.
#if OPENSSL_VERSION_MAJOR >= 4
            const int named=SSL_set1_dnsname(s->provider,c->expected_name);
#else
            const int named=SSL_set1_host(s->provider,c->expected_name);
#endif
            if(named!=1||SSL_set_tlsext_host_name(s->provider,c->expected_name)!=1){
                tls_stream_destroy(s);return result(net_tls_error);
            }
        }
    }
    *out=s;return result(net_ok);
}
void tls_stream_destroy(NetTlsStream *s){
    if(s){SSL_free(s->provider);BIO_free(s->network);net_tls_context_release(s->context);free(s);}
}
bool tls_stream_ready(const NetTlsStream *s){return s&&s->ready;}
NetResult tls_stream_pump(NetTlsStream *s){return pump(s);}
NetResult tls_stream_handshake(NetTlsStream *s){
    if(!s)return result(net_invalid);
    if(s->ready)return result(net_ok);
    const auto before=pump(s);if(before.status!=net_ok&&before.status!=net_would_block)return before;
    ERR_clear_error();errno=0;const int rc=SSL_do_handshake(s->provider);const int saved=errno;
    const auto r=rc==1?result(net_ok):ssl_result(s,SSL_get_error(s->provider,rc),saved,true);
    if(r.status!=net_ok&&r.status!=net_would_block)return r;
    const auto after=pump(s);if(after.status!=net_ok&&after.status!=net_would_block)return after;
    if(rc==1)s->ready=true;
    return r;
}
NetResult tls_stream_write(NetTlsStream *s,const void *data,size_t size){
    if(!s||!s->ready||!data||!size||s->shutdown_sent||s->shutdown_wants_write)return result(net_invalid);
    const auto before=pump(s);if(before.status!=net_ok&&before.status!=net_would_block)return before;
    if(s->read_wants_write)return result(net_would_block);
    // SSL_write WANT_WRITE prohibits other SSL I/O until this exact call
    // completes; the raw pump may still drain both ciphertext directions.
    if(s->pending_write){
        if(data!=s->pending_write||size<s->pending_write_size)return result(net_invalid);
        size=s->pending_write_size;
    }else{
        // Never start a new record under output pressure. The caller can
        // continue SSL_read and advance the peer even if both send queues fill.
        if(BIO_ctrl_get_write_guarantee(SSL_get_wbio(s->provider))<cipher_capacity)return result(net_would_block);
        if(size>SSL3_RT_MAX_PLAIN_LENGTH)size=SSL3_RT_MAX_PLAIN_LENGTH;
    }
    size_t written{};ERR_clear_error();errno=0;
    const int rc=SSL_write_ex(s->provider,data,size,&written);const int saved=errno;
    if(rc==1){
        s->pending_write=nullptr;s->pending_write_size=0;s->write_wants_write=false;
        return written?result(net_ok,written):result(net_tls_error);
    }
    const int kind=SSL_get_error(s->provider,rc);
    auto r=ssl_result(s,kind,saved,false);
    if(r.status==net_would_block){
        s->pending_write=data;s->pending_write_size=size;s->write_wants_write=kind==SSL_ERROR_WANT_WRITE;
    }else if(r.status==net_closed)r=result(net_tls_error);
    return r;
}
NetResult tls_stream_read(NetTlsStream *s,void *data,size_t size,bool drain){
    if(!s||!s->ready||!data||!size)return result(net_invalid);
    const auto before=pump(s);if(before.status!=net_ok&&before.status!=net_would_block)return before;
    if(s->write_wants_write||s->shutdown_wants_write)return result(net_would_block);
    if(s->pending_read){
        // Closing discards preceding application bytes. Finish the previous
        // parser read into its still-live ring buffer before draining more.
        if(!drain&&(data!=s->pending_read||size!=s->pending_read_size))return result(net_invalid);
        data=s->pending_read;size=s->pending_read_size;
    }
    size_t read{};ERR_clear_error();errno=0;
    const int rc=SSL_read_ex(s->provider,data,size,&read);const int saved=errno;
    if(rc==1){s->pending_read=nullptr;s->pending_read_size=0;s->read_wants_write=false;
        return read?result(net_ok,read):result(net_tls_error);}
    const int kind=SSL_get_error(s->provider,rc);
    const auto r=ssl_result(s,kind,saved,false);
    s->read_wants_write=r.status==net_would_block&&kind==SSL_ERROR_WANT_WRITE;
    if(s->read_wants_write){s->pending_read=data;s->pending_read_size=size;}
    else{s->pending_read=nullptr;s->pending_read_size=0;}
    return r;
}
NetResult tls_stream_shutdown_write(NetTlsStream *s){
    if(!s||!s->ready||s->pending_write)return result(net_invalid);
    const auto before=pump(s);if(before.status!=net_ok&&before.status!=net_would_block)return before;
    if(s->shutdown_sent)return before; // close_notify ciphertext must have drained
    if(s->read_wants_write)return result(net_would_block);
    ERR_clear_error();errno=0;const int rc=SSL_shutdown(s->provider);const int saved=errno;
    if(rc==1)s->shutdown_sent=true;
    else {
        const int kind=SSL_get_error(s->provider,rc);
        const auto r=ssl_result(s,kind,saved,false);
        if(r.status==net_would_block&&kind==SSL_ERROR_WANT_READ){
            if(!(SSL_get_shutdown(s->provider)&SSL_SENT_SHUTDOWN))return r;
            s->shutdown_sent=true;
        }
        else if(r.status==net_would_block&&kind==SSL_ERROR_WANT_WRITE){s->shutdown_wants_write=true;return r;}
        else if(rc==0&&ERR_peek_error()==0&&(SSL_get_shutdown(s->provider)&SSL_SENT_SHUTDOWN))
            s->shutdown_sent=true; // provider completed first half without an error
        else return r;
    }
    s->shutdown_wants_write=false;
    // The existing closing state drains preceding plaintext through
    // SSL_read until authenticated close_notify. No raw TCP half-close.
    return pump(s);
}
} // namespace veingine::net
#else
namespace veingine::net {
bool net_tls_available(){return false;}
void net_secure_clear(void *bytes,size_t size){
    if(!bytes||!size)return;
#if defined(_WIN32)
    SecureZeroMemory(bytes,size);
#elif defined(__APPLE__)
    if (memset_s(bytes,size,0,size) != 0)
        abort();
#else
    explicit_bzero(bytes,size);
#endif
}
NetTlsContext *net_tls_server_context(const char *,const char *){return nullptr;}
NetTlsContext *net_tls_client_context(const char *,const char *){return nullptr;}
bool net_tls_context_retain(NetTlsContext *){return false;}
void net_tls_context_release(NetTlsContext *){}
bool net_security_valid(NetSecurity s,NetTlsRole){return s.mode==NetSecurityMode::plaintext&&!s.context;}
NetResult tls_stream_create(NetTlsStream **,NetTlsContext *,NetSocket){return {net_invalid,0,0};}
void tls_stream_destroy(NetTlsStream *){}
bool tls_stream_ready(const NetTlsStream *){return false;}
NetResult tls_stream_handshake(NetTlsStream *){return {net_invalid,0,0};}
NetResult tls_stream_write(NetTlsStream *,const void *,size_t){return {net_invalid,0,0};}
NetResult tls_stream_pump(NetTlsStream *){return {net_invalid,0,0};}
NetResult tls_stream_read(NetTlsStream *,void *,size_t,bool){return {net_invalid,0,0};}
NetResult tls_stream_shutdown_write(NetTlsStream *){return {net_invalid,0,0};}
}
#endif
