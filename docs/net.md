# Networking

Public C++ namespaces and headers:

- `veingine::net`: `<veingine/net/socket.hpp>` for UDP/TCP sockets, addresses and polling; `<veingine/net/peer.hpp>` for framed TCP peers.
- `veingine::session`: `<veingine/session/types.hpp>` for shared session configuration/events/IDs; `<veingine/session/server.hpp>` for the server and `<veingine/session/client.hpp>` for the client.

Linux/POSIX transport with nonblocking IPv4/IPv6 TCP and UDP sockets. An explicit
`NetSocket` initialized with `{}` owns one descriptor; `net_close` releases it.
Do not copy an owning socket to another owner. Open/listen/accept require a
closed destination. Addresses accept numeric IPv4/IPv6 literals (no DNS).
Port zero permits an OS-assigned ephemeral local port.

## Contents

- [Low level](#low-level)
- [Message level](#message-level)
- [Session level](#session-level)
- [Minimal two-client example](#minimal-two-client-example)
- [Independent modules](#independent-modules)

## Low level

- `net_udp_open`, `net_udp_send`, `net_udp_receive`: datagram boundaries are
  preserved. A zero-byte datagram is valid; truncated datagrams are reported
  with the number of bytes actually copied. UDP itself provides no delivery
  guarantee or ordering.
- `net_tcp_listen`, `net_tcp_accept`, `net_tcp_connect`: explicit bind/listen,
  accept, and asynchronous connection initiation. For a pending connection,
  wait for readiness with `net_poll` and call `net_tcp_finish_connect`.
  Close an unsuccessful connection; do not retry completion on a failed fd.
- `net_tcp_send` and `net_tcp_receive`: report transferred bytes. A partial
  transfer is valid, and the caller must keep track of the remaining bytes.
  EOF is distinguished from temporary unavailability.
- `net_poll`: one socket, timeout in milliseconds, returns readiness bits;
  zero bits mean timeout, and error/hangup may accompany readable data.

## Message level

Attach an established or pending nonblocking TCP socket to `NetPeer` with explicit `max_payload` and
`tx_capacity` limits. Ownership moves only on success; UDP, blocking sockets, and TCP listeners are rejected before allocation. A peer allocates its RX
buffer (maximum payload + 8) and TX ring once; queue/flush/receive allocate no
additional storage. Peer objects must not be copied and are not thread-safe.

Wire format (8-byte fixed header, network byte order):

| Field | Width |
| -- | -- |
| Payload length (excluding header) | 4 bytes, unsigned |
| Application-defined channel | 2 bytes, unsigned |
| Application-defined message type | 2 bytes, unsigned |
| Payload | specified length |

Zero-length payloads are valid. Queueing copies an entire frame or returns
backpressure without accepting any bytes. A frame larger than configured
limits is rejected immediately. Flush retains unsent bytes and reports bytes
transferred during that call. Receive returns exactly one complete frame or
would-block while retaining partial header/payload. A returned payload points
into the peer buffer and remains valid only until the next receive/close.
An oversized frame or EOF mid-frame reports terminal protocol failure; close
and discard that peer. The caller must close the peer after terminal errors.
Clean EOF at a frame boundary reports closed.

TCP provides ordered reliable transport, not application-level acknowledgement
or an exactly-once protocol. No encryption, authentication, session
resumption, RPC schema, replication, prediction, NAT traversal, reliable UDP,
remote host discovery, DNS, rate limiting, or secure Internet deployment is
implemented here. High-level framing is suitable for building such protocols;
it is not a finished production multiplayer stack. Tests bind only the IPv4
loopback interface; no external ports are exposed by the tests.

## Session level

`NetServer` owns its listener and a fixed maximum number of slots. Accepts at
most one connection each poll when a slot is available; excess clients wait
in the OS backlog or are rejected by the OS. Active and handshaking slots
count toward the limit. Every new transport receives a process-local,
monotonically increasing nonzero 64-bit generation, never reused across
servers, clients or reopens. The slot locates storage; generation validates
identity. Exhaustion refuses a new connection instead of wrapping. A server poll visits peers
round-robin and returns at most one event. The caller pumps each client and
server using an increasing monotonic millisecond clock (do not use wall clock).

Channel zero is reserved for the session protocol. A versioned client sends a
hello with a network-order unsigned 32-bit version. The server replies with its
version in a welcome or rejection frame; no application traffic is accepted
before successful negotiation. Application channels are nonzero. Connected,
message, disconnected, version mismatch, timeout, and transport/protocol fault
events are explicit. A server observes a mismatch before rejection drains;
the rejecting session occupies its slot until transport close or timeout.
Returned event message bytes are borrowed; copy them before the next poll.

Send targets an active peer. Broadcast either queues for every active peer or
accepts none if any queue lacks room; all queue capacity and payload limits
are explicit. An empty active set is a valid no-op. The caller must respond to
backpressure by pumping polls and retrying. No hidden unbounded retry queue.

Disconnect starts closing immediately, including when its TX ring is full.
A pending disconnect flag defers queueing the control frame until there is
space behind previously queued outbound data, without any extra allocation.
Once those are written, the transport is half-closed and inbound bytes are
drained until EOF or the configured close timeout. The timeout starts at the
close request, even if the disconnect frame could not yet be queued. Application data received
during local closing is discarded, and no new sends are accepted. This is
transport shutdown, not delivery acknowledgement. Server shutdown stops
accepting immediately, clears incomplete handshakes, and gracefully closes
active peers; no application retry is necessary for a full TX buffer, but
polling must continue until completion or timeout. Explicit
`net_server_close` / `net_client_close` release ownership immediately and may
drop unsent bytes. The handshake/close timeouts are configured separately;
there is no idle timeout or keepalive policy.

A version match only establishes protocol compatibility; neither peer is
authenticated and no encryption or anti-abuse mechanism is present. Multiplayer
state sync remains a separate future layer.

Use the engine build to integrate, or run the standalone regression:
```sh
c++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -O2 -Imodules/net/include \
  modules/net/src/net.cpp modules/net/tests/net_test.cpp -o /tmp/veingine_net_test
/tmp/veingine_net_test
```

## Minimal two-client example

The application owns serialization: here it defines a 32-bit unsigned integer
payload using explicit network byte order. The engine does not interpret it.
This example runs a server and two clients in one process on loopback. A
production application drives the same calls from its own event loop.

The complete compilable example is [session_demo.cpp](../examples/session/session_demo.cpp).
Run `veingine_session_demo` from the root build or configure `examples/session` separately (also registered as a CTest).


The example's tiny bounded messages fit its configured TX capacity; real
applications must treat `net_backpressure` as retryable and preserve application
messages until accepted. TCP retransmission is performed by the operating system,
and TCP's ordered byte stream does not imply application acknowledgement.
UDP datagrams are not made reliable by the TCP transport. The regression's
controlled UDP omission, duplication and reordering are injected by the test
sender; they demonstrate that no automatic application-level recovery occurs,
not real network loss simulation.

Latency diagnostics report nearest-rank p50/p95/p99/max from 256 loopback
round trips after 32 warmups, with a 4-byte request and identical response.
The samples measure a same-process ping/pong (including API calls, framing,
polling and scheduling), not WAN latency or throughput. There are no performance
threshold assertions. The test suite also sends 64 ordered variable-length frames
with adversarial fragmentation, saturates a slow session while another peer
completes 32 ordered round trips, and checks deterministic close timeout with a
caller-controlled clock. Wrapped TX ring segments are sent together via
`sendmsg` scatter/gather, avoiding extra tiny TCP writes and delayed ACK stalls.


## Independent modules
`veingine::net` owns endpoints, nonblocking sockets, TCP/UDP and bounded frames.
`veingine::session` depends only on net and owns versioned connections, peer IDs,
routing and shutdown. Build and test each independently:

```sh
cmake -S modules/net -B /tmp/vein-net -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-net -j2
ctest --test-dir /tmp/vein-net --output-on-failure
cmake -S modules/session -B /tmp/vein-session -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-session -j2
ctest --test-dir /tmp/vein-session --output-on-failure
```
