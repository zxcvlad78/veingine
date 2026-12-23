#include "veingine/session/replication.hpp"
namespace veingine::session {
net::NetResult replica_send_server(net::Replicator *r, NetServer *s, NetPeerId peer, uint16_t channel,
                                   uint16_t type, uint64_t sequence,net::ReplicaFilter filter) {
    if (!r || !s)
        return {net::net_invalid, 0, 0};
    const void *packet{};
    size_t written{};
    if (net::replica_encode_view(r,sequence,&packet,&written,filter) != net::REPLICA_OK)
        return {net::net_invalid, 0, 0};
    return net_server_send(s, peer, channel, type, packet, written);
}
net::ReplicaStatus replica_receive(net::Replicator *r, const NetSessionEvent &event,NetPeerId authority,uint16_t channel,uint16_t type) {
    if (!authority.generation||event.peer.slot!=authority.slot||event.peer.generation!=authority.generation||
        event.kind != net_session_message || event.message.channel != channel || event.message.type != type)
        return net::REPLICA_INVALID;
    return net::replica_apply(r, event.message.data, event.message.size);
}
} // namespace veingine::session
