#include "assets.hpp"
#include "transport.hpp"
#include "security_config.hpp"
#include "veingine/loop/clock.hpp"
#include "veingine/loop/driver.hpp"
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
namespace v=veingine::examples::veinbash;
namespace l=veingine::loop;
namespace {
volatile sig_atomic_t stopping{};
void stop_signal(int){stopping=1;}
struct Service {
    v::MatchRuntime *match{};
    v::server::LocalTransport *transport{};
    l::LoopState loop{};
    uint64_t limit{};
    bool fault{};
};
bool service_now(void *opaque,uint64_t *out){
    auto &s=*static_cast<Service *>(opaque);
    if(stopping)l::loop_stop(&s.loop);
    return l::loop_monotonic_now(nullptr,out);
}
bool service_tick(void *opaque,const l::LoopTick *){
    auto &s=*static_cast<Service *>(opaque);
    // Stop explicitly on scheduler overload. A server never silently drops
    // authoritative time (the shared LoopState exposes all dropped debt).
    uint64_t now{};
    if(s.loop.stats.dropped_ns||(s.transport&&(!l::loop_monotonic_now(nullptr,&now)||
        !v::server::transport_tick(s.transport,now/UINT64_C(1000000))))||
        !v::match_tick(s.match)){s.fault=true;return false;}
    return !stopping&&(!s.limit||s.match->tick<s.limit);
}
bool install_signals(){
    struct sigaction action{};
    action.sa_handler=stop_signal;
    return !sigemptyset(&action.sa_mask)&&!sigaction(SIGINT,&action,nullptr)&&!sigaction(SIGTERM,&action,nullptr);
}
}
int main(int argc,char **argv){
    if(argc<1||size_t(argc)>SIZE_MAX/(2*sizeof(const char *)))return 2;
    auto **scratch=static_cast<const char **>(calloc(size_t(argc)*2,sizeof(const char *)));
    if(!scratch)return 1;
    v::server::Options options{};
    if(!v::server::options_parse(argc,argv,scratch,&options)){
        fprintf(stderr,"Usage: veinbash_dedicated --assets DIRECTORY --catalog PATH --map KEY [--map-seed N] [--mod KEY]... [--ticks N] [--port N [--bind-address IP] --seat PLAYER]... [--loopback-port N] [--tls-cert PEM --tls-key PEM] [--admission-file PRIVATE_ROSTER --admission-pending N --admission-timeout-ms N] [--load-save PATH] [--save-on-stop PATH] [--replace-save yes] [--save-file-mib N] [--save-scratch-mib N] [--save-row-limit N] [--snapshot-rows N --snapshot-mib N --snapshot-pending-mib N]\n");
        free(scratch);return 2;
    }
    if(!v::server::session_save_output_available(options)){
        fprintf(stderr,"Headless save target already exists, is not a regular file, or is inaccessible; use --replace-save yes only for explicit replacement\n");
        free(scratch);return 1;
    }
    v::server::MatchSession session{};
    if(!install_signals()){free(scratch);return 1;}
    if(!v::server::session_open(&session,options,&stopping)){
        free(scratch);fprintf(stderr,"Headless match startup failed\n");return 1;
    }
    const auto step=session.match->step_ns;
    if(options.ticks&&options.ticks>=UINT64_MAX-session.match->tick){
        fprintf(stderr,"Headless tick limit exceeds authority clock range\n");
        free(scratch);v::server::session_close(&session);return 1;
    }
    Service service{};service.match=session.match;service.limit=options.ticks?session.match->tick+options.ticks:0;
    uint16_t port{};
    if(options.listening){
        auto *tls=options.tls_cert?v::server::local_tls_server_context(options.tls_cert,options.tls_key):nullptr;
        if(options.tls_cert&&!tls){free(scratch);v::server::session_close(&session);
            fprintf(stderr,"TLS unavailable or certificate/private key rejected; plaintext fallback disabled\n");return 1;}
        const veingine::net::NetSecurity security{tls?veingine::net::NetSecurityMode::tls:veingine::net::NetSecurityMode::plaintext,tls};
        service.transport=v::server::transport_open(session.match,{options.port,options.seats,options.seat_count,session.authority_fingerprint,security,options.admission_file,options.admission_pending,options.admission_timeout_ms,options.projection_limits,options.projection_pending_bytes,options.bind_address},&port);
        veingine::net::net_tls_context_release(tls);
        if(!service.transport){
            const bool needs_motion_wire=session.match->world.mobility!=nullptr;
            const bool needs_armor_wire=v::combat_has_armor(session.match->combat);
            free(scratch);v::server::session_close(&session);
            fprintf(stderr,"%s\n",needs_motion_wire?"Locomotion profiles require a newer effective-speed network protocol":
                needs_armor_wire?"Armor profiles require a newer exact-item condition network protocol":"Listener, configured seat or private admission roster rejected");
            return 1;
        }
    }
    free(scratch);
    uint64_t now{};
    // Technical overload policy, not game speed: abort if more than one
    // second of work is owed instead of skipping authoritative ticks.
    constexpr uint64_t max_debt_ns=UINT64_C(1000000000);
    const auto catchup=step?uint32_t(max_debt_ns/step):0;
    if(!catchup||!l::loop_monotonic_now(nullptr,&now)||
       l::loop_init(&service.loop,{step,max_debt_ns,catchup,step},now)!=l::LOOP_OK){
        v::server::transport_close(service.transport);v::server::session_close(&session);return 1;
    }
    veingine::net::NetAddress endpoint{};veingine::net::net_tcp_endpoint(&endpoint,options.bind_address,options.port,true);
    const bool local=veingine::net::net_address_is_loopback(&endpoint);
    fprintf(stdout,"HEADLESS_READY map=%s players=%u step_ns=%" PRIu64 " mods=%u selection=%" PRIu64 " generation=%u seed=%u authority=%" PRIu64 " tick=%" PRIu64 " transport=%s",
            options.map,session.match->player_count,step,session.resolved_mods,session.selection_fingerprint,
            session.match->world.content->generation_version,session.match->world.content->generation_seed,session.authority_fingerprint,session.match->tick,
            options.listening?(local?(options.admission_file?"loopback-tls-authenticated":options.tls_cert?"loopback-tls-unauthenticated":"loopback-unauthenticated"):"tls-authenticated"):"disabled");
    if(options.listening)fprintf(stdout," port=%u",unsigned(port));
    fputc('\n',stdout);
    fflush(stdout);
    const l::LoopDriver driver{&service,service_now,l::loop_sleep_until};
    const auto status=l::loop_run(&service.loop,driver,{&service,service_tick,nullptr,nullptr});
    bool success=!service.fault&&!service.loop.stats.dropped_ns&&status==l::LOOP_STOPPED&&
        (stopping||(service.limit&&session.match->tick==service.limit));
    if(service.transport){
        const auto stats=v::server::transport_stats(service.transport);
        fprintf(stdout,"LOCAL_RPC connected=%" PRIu64 " accepted=%" PRIu64 " rejected=%" PRIu64
            " malformed=%" PRIu64 " limited=%" PRIu64 " reply_failures=%" PRIu64 "\n",
            stats.connected,stats.accepted,stats.rejected,stats.malformed,stats.rate_limited,stats.reply_failures);
        fprintf(stdout,"LOCAL_ADMISSION deferred=%" PRIu64 "\n",stats.admission_deferred);
        fprintf(stdout,"LOCAL_AUTH accepted=%" PRIu64 " denied=%" PRIu64 " timeout=%" PRIu64 "\n",
            stats.auth_accepted,stats.auth_denied,stats.auth_timeout);
        v::server::transport_close(service.transport);
    }
    // No remote peer can mutate authority after the transport has closed.
    // Persistence occurs only at a clean fixed-tick boundary, never on a
    // scheduler/transport/simulation fault.
    if(success&&options.save_on_stop){
        const auto saved=v::server::session_save(session,options);
        if(saved==v::MATCH_SAVE_OK)fprintf(stdout,"HEADLESS_SAVE_WRITTEN tick=%" PRIu64 "\n",session.match->tick);
        else{fprintf(stderr,"HEADLESS_SAVE_FAILED: %s (%u)\n",v::match_save_status_name(saved),unsigned(saved));success=false;}
    }
    fprintf(success?stdout:stderr,"%s tick=%" PRIu64 " entities=%u dropped_ns=%" PRIu64 " reason=%u\n",
        success?"HEADLESS_STOPPED":"HEADLESS_FAILED",session.match->tick,
        veingine::ecs::ecs_entity_count(session.match->world.ecs),service.loop.stats.dropped_ns,unsigned(status));
    v::server::session_close(&session);
    return success?0:1;
}
