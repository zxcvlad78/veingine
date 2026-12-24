# Veinbash dedicated process (first headless slice)

Build independently on Linux (same LuaJIT/AssetServer and authoritative
simulation as the game, no SDL window, renderer, audio or presentation):
```sh
cmake -S examples/veinbash/server -B build-server -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-server -j 1
ctest --test-dir build-server --output-on-failure
build-server/veinbash_dedicated --assets examples/veinbash/assets --catalog session_catalog.lua --map reach_of_the_fallen
```
An explicit `--ticks N` provides a finite paced run. SIGINT/SIGTERM ends the
service at a tick boundary. A selected map and optional repeated `--mod KEY`
are resolved through the same actual catalog. The process loads only the four
authoritative role files, keeps their typed leases until MatchRuntime is
destroyed, and fails before readiness if any authored data is invalid.
Fixed tick length comes from match config. Scheduler overload fails explicitly
rather than silently skipping authoritative time.

## Local development RPC only

Default startup still opens no listener. Explicit opt-in local testing:
```sh
build-server/veinbash_dedicated --assets examples/veinbash/assets --catalog session_catalog.lua --map reach_of_the_fallen --loopback-port 0 --seat covenant --seat wayfarers
```
Only 127.0.0.1 is bindable in this slice; port 0 uses an ephemeral port printed
at readiness. Seats are explicit, unique authored player IDs selected by the
server operator. The first completed local handshake receives the first free
valid seat. **This is deliberately unauthenticated and unsuitable for
untrusted local peers, LAN or Internet deployment.** Transport generations are
not identity credentials.

The common typed RPC registry exposes only assigned-player info and the
existing portable actor order schema, and an opt-in bounded observation pull. It sends no owner identity with intents,
never takes ECS mutations from clients, and delegates to the canonical
MatchRuntime owner/visibility/native action gate. Replies disclose only
acceptance, processed order RPC ordinal and current authoritative tick, not hidden target existence or
native denial details. Requests are bounded per peer per tick and globally;
one pending reply per peer is retried without executing its action again.
A non-draining or stale peer loses authority; the current local process close
does not guarantee delivery of all acknowledgements. RPC call duplicate IDs
are rejected within a transport generation. No cross-reconnect idempotence or
client physical prediction/reconciliation yet.

The actual test launches a separate dedicated process and connects two TCP
clients, checks accepted own orders, denied foreign/unknown IDs, malformed RPC
and unexpected application channels, rate limiting, and generation-safe
reconnection. An independent real socket/MatchRuntime fixture verifies
movement changes the authorized actor and leaves the foreign actor unchanged;
a test-only nonblocking stream socketpair causes deterministic genuine
backpressure after a validated handshake and confirms deferred acknowledgement
without repeating the action. Stale peer and stale owner generation tests deny
authority. No graphics/audio/presentation library is linked.

## Read-only local projection v3

The server captures the exact four authoritative entrypoint role byte spans
from raw AssetServer leases and decodes those SAME bytes through the normal
typed memory loaders. The subset fingerprint is noncryptographic and is not
authentication or a complete dependency hash. A different expected fingerprint
rejects the pull before any raw frame is sent.

One pull returns only live player-owned or currently fog-visible actors of
known players, with stable IDs, transform and optional health via the common
ECSDB schemas. Neutral actors, buildings, corpses, inventory, economy and all
other native components are absent. Two disjoint ECSDB groups identify owned and currently visible foreign rows. Both groups use the same schema; a four-byte little-endian first-group length frames them, no duplicated actor data. The receiver validates both groups, rejects duplicate IDs across groups, and sorts the published rows. A capacity
limit (512 rows, 64 KiB wire) fails the pull closed instead of silently
omitting part of the view. No native handles are exposed. A single shared
writer uses one bounded allocation per server, not one per actor or tick.
The stream is ordered: a raw channel-3 snapshot frame precedes its typed
reply (tick, snapshot ordinal, processed order RPC ordinal and byte count).
A backpressured reply is retried without resending the frame. The receiving
ProjectionInbox allows one outstanding pull and rejects incorrect peers,
channels, repeated frame, length, ack or content. Projection validates the
whole immutable snapshot into a bounded unpublished candidate before swapping
current and candidate; invalid/stale/truncated frames leave current unchanged.
On framing fault close the connection; on reconnect reset the inbox AND
projection since ordinals are transport-generation scoped.

The two actual TCP clients test initially private actor visibility, own
movement with identical authoritative projected pose, currently visible
foreign inclusion via actual fog, dead exclusion, incompatible content,
stale/truncated/wrong tick rejection, and injected replay of a prior request
ID (rejected before execution and peer revoked). Existing local rate, stale
owner and backpressure tests remain. No claims of authentication, privacy
against a malicious local peer capable of choosing a seat, WAN, N-player
scale, complete game replication, interpolation, full movement prediction, lobby,
Connect Server UI, or full save/load. Those remain explicit future work.

## Reusable remote client

`remote_client.hpp` implements a local TCP/RPC client whose caller supplies
an independently computed exact authority fingerprint, snapshot interval,
bounded intent queue capacity and presentation prediction horizon. It owns no
local MatchRuntime. The connection is not ready until typed seat info matches
the expected signature and a full immutable projection commits. A failure or
disconnect destroys that projection; there is no fallback to local authority.
The receiver uses one outstanding pull or one outstanding order. A successful
order must be followed by a matching processed-order projection before
retiring its sequence as reconciled. Explicit rejection retires it without
prediction. Transport loss or timeout abandons all unresolved intents and does
not automatically reconnect or replay possibly committed commands. A bounded
result history exposes the most recent outcomes, including abandonment.

`remote_preview` returns a copy of the authoritative transform, optionally
moving only a currently owned actor with an outstanding non-appended Move
intent toward its destination at caller-supplied authored presentation speed.
Elapsed time is capped by the prediction horizon. No local physics, resource
changes, pathfinding, damage or health changes are simulated; no prediction
is applied to a foreign actor. A matching snapshot replaces the preview
baseline. This is intentionally a first presentation-only predictor, not
full game/client-side prediction: collision-aware movement replay, smoothing,
interpolation, server tick synchronization, authoritative prefab/render metadata
and integration with actual graphical client remain open. No Connect UI has
been wired or claimed complete.

Cloud loopback tests exercise two reusable remote clients, actual fog-visible
foreign rejection and no preview, a deliberately delayed server with immutable
authoritative position and bounded cosmetic preview, ordered queue capacity,
two exactly-once acknowledgements and reconciliations, native order rejection,
missing response deadline abandonment, independently mismatched content and
disconnect. Existing low-level replay, malformed wire, generation and
backpressure tests remain. TCP guarantees ordered reliable delivery while
connected; no UDP packet-loss recovery, authentication or WAN claim.

## Generated map selection

The standalone service accepts `--map-seed N` (0…4294967295) only on a
catalog entry declaring the supported generator version. Omitting it uses
that entry's default. An authored selection with override is rejected, not
silently treated as generated. The immutable scenario loader receives the
selected seed before registration; the decoded generation version and seed
must match the catalog selection. The exact four-role fingerprint also
incorporates the selected generated version and seed through the common
session selection fingerprint. The ready diagnostic reports generation,
seed and authority fingerprint; this is compatibility, not authentication.
Independent bootstrap tests decode and compare the selected terrain and
placements, verify zero/default/max seed, actual TCP fingerprint mismatch
rejection and matching seed projection, and unchanged authored scenario.

## Owned building projection and stock v5

The same bounded canonical ECSDB projection now includes live placed building
and construction-state entities. An explicit mover capability tag and the
native ConstructionState boolean distinguish actual runtime capabilities;
stable ID, transform, optional health, and authored prefab/player metadata
are shared, not a duplicated category-specific protocol. Own buildings are
always included; foreign buildings only when the authoritative target-center
fog rule reports visible. An owned building with an actual inventory container
publishes the live ledger aggregate units, mass and stack count. A foreign
building has **no stock component**, even when visible. The decoder rejects a
stock component in the foreign group before replacing any published snapshot.

The typed read-only `veinbash.stock.read` RPC accepts the expected authority
fingerprint, the stable building ID and an authored resource key. The server
resolves the building under the same seat/generation gate, verifies actual
live ownership and container capability, and reads actual inventory quantity
(including individual instances where the native ledger supports them). Every
denied/foreign/stale/unknown request uses the same coarse error. It returns
only tick and quantity, never foreign stock, arbitrary ECS state, inventory
mutation, or privileged resource enumeration. The client exposes one bounded
outstanding stock query; no cached quantity remains available after ownership
loss or disconnect. A result is a sampled authority tick, not predicted stock.
The graphical diagnostic now renders actual building/unfinished-site meshes
and displays owned summary in selection title; no full inventory HUD or
resource/deposit replication claimed.


## Per-seat fog and visible finite resources v6

Protocol 6 intentionally rejects v5 clients. In addition to the v5 owned
and visible entity groups, each snapshot contains a shared ECSDB schema
group for live deposits (stable identity, actual pose, authored deposit and
resource ordinals, access cell and remaining quantity), and an ECSDB schema
envelope with a packed 2-bit authority fog grid. A deposit is projected only
if its actual native access cell is currently visible to this seat. Explored
or unknown cells never replicate its current quantity; a visible depleted
deposit may report zero. Foreign live actors and buildings are checked
against the same frame's current visibility grid. Own building stock retains
the v5 ownership gate. No inventory or arbitrary component serialization.

The client validates dimensions, value range, unused bits, monotonic fog
revision, byte identity at an unchanged revision, membership and cross-group
duplicates before atomically publishing all groups and fog. Bounded caps
are 512 actor/building rows, 4096 visible deposit rows (the current content
limit), 64 KiB packed fog and 256 KiB complete wire frame; overflow fails
closed. On the authored map the fog/deposit fixture can exceed 1024 visible
resources; no truncation. Full snapshots are not a delta protocol, and
bandwidth for large matches is unproven.

Native TCP fixtures compare every actual cell and finite visible quantity
for two distinct seats, verify a visible source is depleted to zero, hidden/explored stock absence and malformed
frame atomicity, and execute a real typed Gather through normal match
authority. The actual Gather delivered nine units (finite source 32→23,
owned storage 0→9); the other seat's foreign order was denied. Real
graphical loopback tests on authored, natural v3 and shoregroves v4 seed 0
render the same per-seat fog and visible deposits, with actual Move orders.
Local unauthenticated development transport only; no WAN or full
multiplayer support claim.


## Authoritative physical placement v7

A separately registered typed portable placement capability accepts only the
canonical native keys for headquarters/site placement, an authored building
prefab key and finite world coordinates. It contains no local handles, owner,
stock, cost, health or arbitrary immediate-command payload. The same Match
boundary resolves the trusted peer seat, authored starting-building identity,
current visibility, existing HQ, footprint, foundation, actor occupancy and
capacity. Site placement installs one real empty unfinished construction
entity, not an imaginary purchase: physical materials are delivered and the
existing Construct order cannot work until the real site has requirements.
The schema is shared with the portable adapter; the RPC transport never
duplicates placement or construction rules.

Placement and actor orders advance the same processed call ordinal and use
one bounded RemoteClient queue, acknowledgement and snapshot reconciliation.
No placement prediction or local ECS simulation is performed. New duplicate
HQ/site intents and prior call ordinal replays cannot create a second
entity or fabricate stock; reply retry does not execute the command again.
Protocol v7 intentionally rejects v6 peers. The coarse denial intentionally
does not reveal hidden/foreign state.

Native TCP tests exercise two distinct seats, spoofed arbitrary immediate
key, unknown prefab, hidden/foreign denial, actual HQ and empty site,
duplicate/replay, insufficient materials and true finite Gather to the
newly founded HQ. The reusable client verifies no local predicted HQ and
the real authority snapshot after acceptance. The actual graphical smoke
for authored/v3/v4 maps now places the absent HQ using the same client
queue, then sends Move, with both seats rendering authoritative entities.
Local unauthenticated development transport only; authored static terrain
and seed are pre-known content, not secret. The fog projection protects
current state, not pre-known static map geometry or anti-cheat guarantees.


## Per-generation compatibility gate v8

A completed local transport handshake or SessionInfo reply does not authorize
a mutating command. The connection must first ask for the exact authority
fingerprint and the server must successfully enqueue its actual bounded
projection frame. Order and Placement both check that gate before advancing
the processed mutation ordinal or touching MatchRuntime. An incompatible
snapshot request clears the gate, so a matching queued frame is necessary
again. A new connection generation starts without compatibility, regardless
of the previous occupant of its seat. Failure to queue the initial frame
does not open the gate. Read-only stock queries retain their existing exact
fingerprint and live ownership validation.

Two actual raw TCP peers test pre-sync and mismatched mutation denial,
including legitimate own intent, exact actor pose and stock unchanged, no
new entity or processed ordinal, independent per-seat compatibility, later
mismatch revalidation and reconnect generation reset. A matching snapshot
then permits normal native orders and placement. Honest RemoteClient already
uses this sequence, so no client-side simulation or new permission path is
needed. The protocol is v8; v7 peers are intentionally incompatible. This
is a compatibility boundary, not authentication or proof that a hostile
client possesses/installed the exact content (the public compatibility
fingerprint is not a secret). Local unauthenticated development transport
only.

## Operator checkpoints (same portable format as local matches)

Use `--save-on-stop PATH` to atomically create a portable checkpoint after a
clean fixed tick on SIGINT/SIGTERM or when the requested additional tick count
ends. The transport is closed before saving; failed simulation, transport or
scheduler state is never persisted. There is no remote save endpoint.
Existing target paths are rejected unless the operator supplies
`--replace-save yes`; this only authorizes replacement of the explicitly
named output. The engine's atomic writer also detects a concurrent create
after startup preflight. Load via `--load-save PATH` with the same exact
selected map, mod set and seed. The exact four root authority input leases
are fingerprinted and decoded, and the checkpoint candidate must validate
before any server listener/READY publication. Failure exits nonzero. No
client-render, audio or presentation assets are needed.

`--ticks N` is the number of **additional** authoritative ticks in this
process, including after loading a nonzero tick. Without it, service continues
until a termination signal. Startup emits the initial `tick=` in
`HEADLESS_READY`; a clean successful save emits `HEADLESS_SAVE_WRITTEN` and
the final authoritative tick. Loading/restoring does not replay prior
network intents or transport state. Reconnecting peers receive fresh
authoritative snapshots from the restored match. Default cold save budgets
are 64 MiB file and scratch, and 1,048,576 rows; override independently with
`--save-file-mib N`, `--save-scratch-mib N`, `--save-row-limit N`.
The format is not a cross-version migration or cryptographic authenticity
guarantee; see `../docs/SAVES.md`.


## Current visible authority environment v9

Each v9 snapshot contains the current global EnvironmentSample via one
canonical component schema, with the three ECSDB entity groups and packed
per-seat fog. It includes actual sampled day phase, normalized sun and wind
directions, light/ambient/sky/ground/fog/clear tone, sight, current weather
profile ordinals/mix, rain, wind and night. It does **not** contain checkpoint
RNG, future weather schedule/durations, mutable weather clocks or arbitrary
ECS state. Sample bounds derive from the existing authored tone constraints.
A malformed sample or an otherwise valid differing sample at the same
authority tick rejects the whole frame without publishing any group or fog.
The current sample schema is intentionally separate from the durable save
environment checkpoint, which retains its existing schema and exact RNG.

Two independent actual TCP seats are compared byte-for-byte with the native
sample at an identical authority tick, then the fixture advances real
night/rain state through the existing native environment path. The remote
view uses the same presentation functions as the local game for directional
lighting, sky/ground/fog, clear color, PBR wind and authored rain through the
existing instanced shader; no local weather simulation/audio is added.
Actual graphical tests use an isolated accelerated authored climate fixture
only for the remote environment diagnostic (not production config), with
real server day/night captures and rain submission. v9 intentionally rejects
v8 clients. The local compatibility gate remains in force and no
authentication/WAN/full multiplayer claim is made.


## Existing portable Attack, Stop and physical Haul

No protocol version/schema change: the existing portable actor order registry
already resolves stable actor/source/target IDs, authored resource keys and
order keys through MatchRuntime. The remote presentation context now uses
those existing capabilities for visible hostile Attack, authored Stop,
Shift-append, and physical Haul from an actually queried owned stock building
to a distinct actual owned building/site. A sampled stock quantity is a
read at a known authority tick, not an inventory prediction or a guarantee
the source still holds that amount when the server executes intent.

The reusable RemoteClient prioritizes queued mutation intent over optional
stock reads/scans while retaining a bounded single already-sent read and
the v8 verified-snapshot mutation gate. CPU-only remote stock/context
helpers are linked into the native loopback test, never the dedicated
production binary. Tests exercise actual TCP hidden/foreign Attack denial,
live rival HP 120→108, owned Stop canceling subsequent strikes, foreign
source/worker/destination denial, physical Haul source 9→8 and site 0→1 with
conserved total; the actual reconnecting RemoteClient helper samples the
remaining 8 units and delivers site 1→9, total 9 conserved. No new economy
logic, local inventory/health mutation or fake UI values.

## Optional server-verified TLS on loopback

Compile with `-DVEINGINE_NET_TLS=ON` (OpenSSL 3, TLS 1.3). Existing
plaintext local development is unchanged when these options are absent.
For TLS, supply **both** operator-selected PEM paths:

```sh
veinbash_dedicated --assets DIRECTORY --catalog session_catalog.lua --map reach_of_the_fallen \
  --loopback-port PORT --seat covenant --tls-cert CERT_CHAIN.pem --tls-key PRIVATE_KEY.pem
veinbash_remote --assets DIRECTORY --map reach_of_the_fallen --port PORT \
  --tls-ca TRUST_CA.pem --tls-host localhost
```

The main `veinbash_client` accepts the same client `--tls-ca` and
`--tls-host` pair for its Connect menu. The host value is an expected
certificate SAN DNS name or numeric IP, not a way to change the loopback
address. Files are explicit cold operator inputs, not game assets or save
data. Resolved regular inodes are pinned for provider file loading; the
private key must be owned by the process user and inaccessible to group
and other. Key material is not a CLI value, logged, copied into assets or
serialized. Missing/invalid context or certificate verification fails
closed, with no plaintext fallback or automatic local match.

This phase is deliberately **server certificate verification only**.
`HEADLESS_READY` reports `loopback-tls-unauthenticated`; player admission
and seat assignment retain the local development policy and are not
authenticated by TLS itself. No remote-interface bind or WAN deployment
is enabled. See the net module README for provider/handshake details.

Tests generate ephemeral CA/leaf keys outside shipped assets. Actual
two-client TCP verifies distinct seats, typed HQ/Stop authority and
negative certificate/content/transport cases. Actual graphical Connect
uses the same RemoteClient; unverifiable server SAN returns to the
retained menu without constructing a local match. The isolated stand-
alone graphical test also builds its dedicated executable dependency.

## Authenticated loopback seats (protocol 11)

TLS-only is deliberately distinct from player admission. For authenticated
loopback operation, also pass `--admission-file PRIVATE_ROSTER`. This replaces
`--seat` flags; an operator-owned, private regular file is the sole principal
to authored-player mapping. Its format is:

```text
VEINBASH_ADMISSION_V1
PRINCIPAL<TAB>AUTHORED_PLAYER_KEY<TAB>SHA256_HEX_OF_32_RANDOM_TICKET_BYTES
```

One record per permitted principal/seat. Use actual tab characters and
lowercase hex. Duplicate principals, seats or digests, unknown authored
players and malformed records reject startup. File mode must deny group and
other access; the process user owns the resolved inode. Opaque random
tickets are **not passwords**. Generate each using a trusted CSPRNG
(e.g. `openssl rand 32` into a private file), encode its raw bytes as
64 lowercase hex characters for the client's private ticket file (optional
final newline), and record SHA-256 of those **raw bytes** in the server
roster. Do not copy ticket bytes into the server roster or command line.

Use paired client options `--principal ID --ticket-file PRIVATE_FILE`
in either remote CLI or main Connect menu, together with the existing
`--tls-ca` and `--tls-host`. Authentication cannot be attempted on
plaintext or before the verified TLS/version handshake. The client
reads the private ticket file once; the server uses OpenSSL SHA-256 and
constant-time digest comparison. Temporary ticket/digest and sensitive
application scratch/free ring bytes are explicitly erased. This is
application-owned-buffer hygiene, not a guarantee of erasing all provider
internals, OS swap or process memory available to a privileged attacker.

The optional higher-level session admission pool counts **all accepted
but not authenticated peers**, including incomplete TLS/version
handshakes, separately from authorized seat capacity. Defaults derive
pending capacity from the roster count and the existing call timeout;
operators may set positive `--admission-pending N` and
`--admission-timeout-ms N`. One attempt per active unadmitted generation;
no Info, snapshot, stock or mutation before authentication. Admission binds
only the roster's existing native player and exact peer generation, rejects
a duplicate active seat and reauthentication, and reconnect requires the
same principal's credential. Content compatibility and native ownership
checks still apply independently after authentication.

`HEADLESS_READY transport=loopback-tls-authenticated` denotes this
operator-selected policy, not Internet deployment. `LOCAL_AUTH` reports
only aggregate accepted/denied/timeout counts. The roster, ticket and
digest are never simulation/checkpoint content, logs, shipped assets or
secret CLI values. Operator restart reads the same explicit private roster;
credentials are deliberately not persisted in saves. No public bind,
account service, password authentication, WAN threat-resilience or
credential issuance/revocation service is supplied by this local mode.
TLS-only and plaintext local development remain explicit unauthenticated
modes; attempting required admission without TLS fails closed.

### Authenticated local admission scaling test (Linux)

The `veinbash_admission_scaling_{8,16,32}` CTest fixtures generate authored
maps with that number of independent seats and reverse-order private roster
entries. They run actual simultaneous verified TLS connections: each seat
receives its own stable actor and hall, succeeds on its own orders and stock
queries, and is refused foreign mutations and stock. A second equally sized
pending pool is filled concurrently while established players retain access;
an extra peer cannot complete its version exchange while full. Pending peers
expire, a malformed and an oversized frame are rejected, and an existing seat
reconnects with unchanged ownership. No public listener or production secrets.

The fixture prints per-stage completion latency (not network-only RTT), Linux
TCP_INFO acknowledged and received ciphertext application octets of the admitted
clients (not IP/TCP header or total WAN traffic), and process peak resident memory
from `/proc/pid/status` and `getrusage`. Map sizes/visibility and active entities
vary with seat count, so these are specific controlled-loopback workloads, not
large-world throughput or GPU results. The server still reserves bounded frame
storage per active socket: `projection_wire_limit + net_frame_header_size` RX,
`2*projection_wire_limit + rpc_payload_limit*calls_per_peer` TX, bounded TLS
ciphertext BIOs, provider state and RPC ledger; process RSS is actual resident
pages, not the total allocation bound. No claim of arbitrary-N/WAN capacity.

## Visible actor visual state (protocol 12)

The bounded projection carries the actual appearance code and one ECSDB row
for each occupied equipment slot of an owned or currently visible live actor.
Rows use stable actor IDs and slot/resource ordinals bound to the exact
authority content fingerprint. No appearance RNG seed, item instance ID,
durability, inventory quantity, or hidden actor equipment is exported.
Candidate rows must be sorted, unique and reference a projected mobile actor;
the remote validates the authored resource/slot association. The same
client actor rig, skeleton identity, wardrobe and cosmetic renderer serves
local and remote views. The remote idle/walk pose follows presented motion.
Cargo, action clips, limb visuals, and a live remote portrait are not yet
replicated; the remote portrait remains a type icon. Protocol 11 peers are
intentionally incompatible. The 256 KiB frame limit is unchanged.
