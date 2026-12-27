# Veingine RPC

Asynchronous bidirectional request/response over established Veingine TCP
sessions. The engine is independent of application methods and payload schemas.
Server and client both issue calls and both may handle callbacks. RPC is
a separate module (`veingine::rpc`) using `veingine::session` / `veingine::net` for transport and
`veingine::schema` for the optional typed codec. Public C++ API is in namespace
`veingine::rpc`: include `<veingine/rpc/types.hpp>` for identifiers,
configuration and events, or `<veingine/rpc/endpoint.hpp>` for the owning RPC
context and operations. Dependent session and transport types retain their
own namespaces.

## Contents

- [Ownership and usage](#ownership-and-usage)
- [Typed methods and host authorization](#typed-methods-and-host-authorization)
- [Wire format](#wire-format)
- [Limits and failure semantics](#limits-and-failure-semantics)
- [Example and verification](#example-and-verification)

## Ownership and usage

1. Open a session server or initiate a client connection, then `rpc_open`
   before completing the session handshake.
2. Pump `rpc_poll` with monotonic milliseconds instead of directly polling
   that session. Connected events expose the peer handle needed by `rpc_call`.
   Non-RPC channels and session lifecycle events are forwarded unchanged
   (both server and client peer IDs use their actual non-repeating session generation).
3. `rpc_call` queues a serialized payload with an application method ID and
   caller-specified timeout. Success returns a unique call ID; backpressure
   accepts nothing and leaves the output ID untouched. The caller may retry
   after polling.
4. A peer receives `rpc_request` and may call `rpc_reply` immediately or
   retain the peer/call ID and reply later. A response reports both status
   and opaque application payload. Reply backpressure leaves the inbound
   call pending, allowing retry with identical data.
5. `rpc_cancel` queues a cancellation and releases the outgoing slot only on
   success. The remote gets `rpc_cancelled` if its request is still pending.
   Cancellation does not undo work that has already started or completed.
6. Close the RPC object before destroying its borrowed session. No object is
   thread-safe; do not copy owning structures.

The method table consists of strictly increasing, nonzero `RpcMethodId` values
and remains immutable/caller-owned for the RPC object's lifetime. Method IDs
and payload schemas belong to the application. No method is inferred from a
string, type, or game-specific value. A binary search locates the method.

**Payload lifetime:** the `RpcEvent.data` view (including forwarded session
message data) is valid only until the next `rpc_poll` or close. Copy data needed
for asynchronous work; retain only IDs/metadata across polls. Call/reply payloads
are copied into the existing bounded transport TX ring before returning.

## Typed methods and host authorization

`<veingine/rpc/typed.hpp>` adds a registry of immutable `MethodSchema`
descriptors. Stable keys are sorted into numeric method IDs; a signature
identifies the key, request/response schema and direction. The exact
canonical schema codec is shared with ECSDB. Native values and encoded
scratch are borrowed, bounded by the largest actual registered schema, and
must not be retained after another typed operation. One registry belongs to
one serviced endpoint.

An optional `TypedAuthorization` is supplied at registry creation:
```cpp
// Host-owned policy, not wire data. Resolve exact live peer generation,
// authenticated identity and current role from the application's authority.
bool authorize(void *context, veingine::session::NetPeerId peer,
               const veingine::rpc::MethodSchema &method, const void *value);
auto *methods = veingine::rpc::typed_methods_create(
    descriptors, count, max_wire, max_native, {authorize, host_context});
```

- `MethodSchema::access` is an opaque local integer, **not** a wire field
  or a role supplied by the remote. Nonzero access without an authorizer
  denies incoming requests. Access zero preserves previous permissive
  typed transport behavior when no policy is registered. An installed
  callback decides all incoming requests, including access zero.
- Exact direction, signature, canonical decode and schema domain validation
  happen first. Policy sees the actual peer generation and decoded native
  request, before the event is admitted. False or exception: local
  `rpc_denied`, no native value or raw bytes exposed to handlers. The remote
  receives the existing coarse `rpc_application_error` status. Malformed
  typed requests produce `rpc_invalid_wire`, also without payload. Invalid
  error responses discard unexpected bytes. No wire-version change.
- A denied/malformed request retains only its already bounded incoming call
  slot if TX is congested. Error enqueue is retried by normal RPC polling
  until success, timeout, cancellation or disconnect. A rejected slot
  cannot be answered through the normal reply API; no side rejection queue.
  If the slot budget itself is exhausted, normal overload behavior applies.
- `typed_reply` accepts only an admitted request originating from that
  endpoint with matching live peer generation, call and method. The native
  value may expire while these metadata remain usable for deferred replies.
  Raw `rpc_reply` is a trusted lower-level API and intentionally supports raw
  protocol integrations, including a request observed by typed polling.
- The host callback is read-only and owner-thread-only. Reentrant mutation,
  poll, registry destruction or scratch clearing on the same objects is
  refused; native C++ callbacks remain trusted, not a sandbox. Keep
  application authorization authoritative at action time as well, especially
  for deferred work. Neither TLS nor schema validation grants ownership.

Veinbash uses local access descriptors for pending admission versus a live
assigned seat. The server verifies credentials separately and still checks
current synchronized state, ownership, fog/visibility, rate and domain
rules before applying each order. Wrong-phase requests receive an error
without entering game dispatch. Unassigned, invalid or congested peers
lose authority; a repeated authentication does not reassign the seat.
This is not generic authentication, blanket remote ECS write access, or
proof of public WAN operation.

## Wire format

An application-selected nonzero session channel is reserved exclusively for
RPC. The session message type distinguishes the envelope; the payload fields
are in network byte order. The outer session frame provides payload length.

| Message type | First 8 bytes | Next 4 bytes | Following bytes |
|---|---|---|---|
| 1 request | unsigned call ID | unsigned method ID | application bytes |
| 2 response | unsigned call ID | unsigned RPC status | application bytes |
| 3 cancel | unsigned call ID | must be zero | must be empty |

No zero IDs or zero method IDs are valid. Call IDs increase for the lifetime
of a sender and are paired with the remote slot/generation on the receiver.
An incorrect length, unknown envelope type/status, repeated/decreasing
request ID, or malformed cancellation reports `rpc_invalid_wire`. Unknown
or duplicate response IDs report `rpc_orphan_response`, without completing
another call. Responses from a different peer cannot hijack a pending call.
A caller can decide to disconnect on a protocol violation; reporting an invalid
frame does not automatically close the underlying session.

Response statuses: `rpc_success`, `rpc_method_not_found`,
`rpc_application_error`, `rpc_busy`, `rpc_timed_out`. Payload encoding and
interpretation (including error details) are application-owned.
Unknown methods return a method-not-found response, automatically retried
while its bounded inbound slot is available. If all inbound slots are taken,
the receiver emits `rpc_overloaded` and attempts a busy response immediately.
If its transport queue also has no space, the event explicitly reports
backpressure and the remote caller must time out; there is no hidden unbounded
rejection queue. This is intentional overload behavior.

## Limits and failure semantics

Allocation occurs only when opening the RPC context: two arrays of
`max_calls` slots (one inbound, one outbound), one remote lookup per session
peer capacity, and a single scratch buffer of `12 + max_payload` bytes.
No request/reply/cancel allocates memory per call. Configuration is rejected
if its maximum wire frame cannot fit the underlying session payload/TX capacity.
An empty method table allows outgoing calls but rejects all incoming methods.
Active calls occupy packed slot arrays, with constant-time append, removal and
pending counts. Pending lookups and timeout sweeps visit only active records,
not configured capacity; an empty poll skips slot scanning. Methods use binary
search. Ordering between simultaneous terminal events is unspecified.

The timeout starts at successful queueing (including time spent in the TX
ring), or receipt for inbound work. Timeout releases the slot and emits
`rpc_timeout` even if a cancellation/error notification cannot be queued.
Those notifications are best-effort under overload; the local timeout is not.
A received transport disconnect/fault marks pending calls for terminal
`rpc_disconnected` events. Directly closing the underlying session without
polling bypasses its lifecycle events; normal shutdown should use session
disconnect/shutdown and continue RPC polling. Events are returned one at a time.
Methods and peers must not be trusted merely because version handshake succeeded.

TCP provides ordered reliable bytes, not exactly-once execution. RPC does not
provide authentication, encryption, retry, durable deduplication, distributed
transactions, server discovery, automatic application authorization, UDP reliability, or automatic
rollback. A timed-out call may have executed remotely. A reply received before
the timeout proves only that a remote application sent a response, not that any
durable state change was committed.

## Example and verification

The complete runnable example `examples/rpc/rpc_demo.cpp`
launches a loopback server and client and demonstrates one call in each
direction, with an explicit network-byte-order integer payload and replies.

```sh
cmake -S modules/rpc -B /tmp/veingine-rpc -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/veingine-rpc -j1
ctest --test-dir /tmp/veingine-rpc --output-on-failure
cmake -S examples/rpc -B /tmp/veingine-rpc-example -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/veingine-rpc-example -j1
/tmp/veingine-rpc-example/veingine_rpc_demo
```

The test performs both-sided RPC, independent simultaneous clients,
transport and slot backpressure, retries, unknown and application errors,
cancellation, caller and server timeouts, disconnect, malformed/duplicate
wire messages, out-of-peer responses, pass-through channels, and a same-process
loopback echo benchmark (32 warmups, 256 measured samples, nearest-rank
p50/p95/p99/max). Timing values are diagnostics, not fixed performance assertions.
The explicit `--bench` diagnostics also compare empty real-loopback RPC polls
at capacities 2 and 4096, interleaving 128 samples per capacity (32 polls plus
pending count per sample). Typed tests run on actual local TCP and verified TLS: denied host phase/peer
generation and request values, missing policy, callback exception and
reentry, invalid response data, attempted wrong-method/cross-endpoint replies,
raw-versus-admitted slots and malformed requests. A separate local transport
fixture fills the real TX ring, proves rejected slots are not replyable and
verifies the error arrives exactly once when space returns. No tests open
public ports or require Internet access.
