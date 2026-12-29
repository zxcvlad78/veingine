#pragma once

#include "veingine/session/types.hpp"

namespace veingine::session {

struct NetClient {
    NetSession session{};
    NetSessionConfig config{};
    const void *poll_owner{}; // exclusive higher-level poll token, null for raw session polling
};

net::NetResult net_client_open(NetClient *client, const net::NetAddress *remote, NetSessionConfig config,
                          uint64_t now_ms);
void net_client_close(NetClient *client);
net::NetResult net_client_poll(NetClient *client, uint64_t now_ms, NetSessionEvent *event,
                               const void *poll_owner = nullptr);
net::NetResult net_client_send(NetClient *client, uint16_t channel, uint16_t type, const void *data, size_t size);
net::NetResult net_client_disconnect(NetClient *client, uint64_t now_ms);

} // namespace veingine::session
