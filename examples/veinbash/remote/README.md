# Veinbash remote client (development diagnostic)

Standalone Linux development viewer. It defaults to a loopback TCP session
and supports explicit TLS-authenticated endpoints; no public WAN deployment,
lobby or comprehensive mod loading is verified. It has no MatchRuntime, authoritative world,
local simulation tick, economy, Lua gameplay console or local fallback.
All displayed live actors originate from validated server snapshots. Actor
prefab keys and authored player ordinals are checked against the locally
resolved, exact root-role source fingerprint. The scenario and four
authoritative role decoders consume the exact bytes fingerprinted through the
existing AssetServer. Client configuration and visual assets are local.

The current compatible server protocol is **14**, including projected
authoritative effective speed. Earlier peers are rejected rather than
silently downgraded. Selected actor speed and owner prediction use the
server-provided field. See [mobility](../docs/MOBILITY.md) and the [server](../server/README.md).

Build the diagnostic and dedicated executable together:

    cmake -S examples/veinbash/remote -B build-remote -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build-remote -j1 --target veinbash_remote veinbash_dedicated

Start the local service (terminal one):

    build-remote/server/veinbash_dedicated --assets examples/veinbash/assets --catalog session_catalog.lua --map reach_of_the_fallen --loopback-port 0 --seat covenant --seat wayfarers

Use the printed nonzero port in terminal two:

    build-remote/veinbash_remote --assets examples/veinbash/assets --map reach_of_the_fallen --port PORT

Left click an owned actor, right click terrain to submit Move; arrow keys pan,
wheel zooms, Escape exits. The window title displays the selected stable ID.
The existing authored frame cap/background limit applies. A diagnostic capture
can be requested with `--smoke --capture PATH.bmp`: it proves a real accepted
order and a changing authority position, including frame submission and actual
framebuffer variation, not a graphics benchmark.

This is not yet a playable remote match. It only renders known authored
terrain/water and the server's currently projected live actor base meshes
with idle pose, team tint, standard PBR, shadow and post passes in a dedicated
presentation ECS. Visible buildings/unfinished sites are replicated by protocol v9; an
owned building selection reports actual aggregate ledger stock in the
window title. Foreign visible buildings never carry stock. Actual per-seat fog masks terrain;
only currently visible, nondepleted deposit meshes are shown, with actual
remaining quantities from the server. Right-click a visible resource with an
owned worker selected to send the same typed Gather used by the server:
first select an owned completed stock building as delivery target; if exactly
one exists it is chosen automatically. A seat
without a storage building cannot Gather until it places an HQ. General scenery, equipment, action
animations, HUD, inventory, economy and other commands
remain absent; no invented state is displayed.
A limited presentation-only Move preview is replaced by each server correction;
there is no collision-aware prediction, interpolation or smoothing. Foreign
actors are never predicted and hidden actors never enter the view projection.
Protocol v9 uses a shared ECSDB draft envelope for visual and finite-deposit
metadata plus the actual packed per-seat fog grid without creating a duplicate
world or serializing native handles. Full 256 KiB frame, 512 actor/building,
4096 deposit rows, 64 KiB fog bounds fail closed. No inferred current resource
stock in fog memory. Actual gathered resources and delivery are native authority
test coverage, not a complete interactive economy.

A generated map uses the same catalog key and seed on both commands;
`--map-seed N` is optional and only valid for a generated map.

For a supervised graphical test environment only, set
`-DVEINBASH_REMOTE_TESTS=ON`, build both targets, and run CTest. The test
launches the actual dedicated process and two distinct graphical client
processes, submits real movement, writes two framebuffer BMPs and verifies
the server counted accepted orders. It does not launch on an owner machine
without explicit supervision.

The normal `veinbash_client` menu now also has a **Connect (Local)** route:
select the same map/seed, Launch, enter `localhost` or `127.0.0.1` and the
printed port. The retained UI rejects other hosts, invalid ports and selected
mods; installed-but-unselected mods are allowed. The normal client shell
cleans its presentation resources and calls the same in-process remote
viewer entry point without initializing a local match. Its saved foreground
and background FPS settings can only lower the remote authored cap. This
still launches a development visual observer and Move diagnostic, not full
playable multiplayer. A refused/incompatible connection returns to the retained Connect menu with
 an authored error and the selected map/seed/port. No automatic reconnect or
singleplayer fallback. Closing the interactive viewer also returns to this
menu, where the user can explicitly reconnect or Back out.

The opt-in main client GPU test `veinbash_connect_menu_smoke` (when
`VEINGINE_GPU_TESTS=ON`) uses the real menu TextFields and a separate dedicated
process. It tests a non-local address with an otherwise valid port (rejected),
then enters localhost and connects. It captures the actual menu and actual
server-driven remote view separately and checks that no singleplayer loop
starts. A second opt-in CTest connects the authored selection to a generated
server, observes the real incompatible fingerprint refusal, and verifies the
Connect page was rebuilt with the failure message and no local MatchRuntime.
No owner GPU tests unless explicitly supervised.


## Contents

  - [Physical placement and orders](#physical-placement-and-orders)
  - [Authority weather](#authority-weather)
  - [Contextual Attack, Stop and Haul](#contextual-attack-stop-and-haul)
  - [Explicit connection endpoint](#explicit-connection-endpoint)
- [Independent network service](#independent-network-service)

### Physical placement and orders

In the local remote diagnostic, **H** selects your authored headquarters
and **B** cycles actual authored construction plans. Left-click visible
ground to submit the placement intent; Escape/right-click cancels the mode.
The window title reports queued, authority acceptance, confirmed snapshot
or rejection (no local ghost or local match state). A finished owned HQ
appears only after the actual server snapshot. Select an owned worker and
right-click an owned unfinished site to issue Construct; missing materials
are denied by the native system. Right-click a visible resource for Gather
to an owned finished stock building as above. The smoke diagnostic exercises
actual server HQ placement for a seat without an authored initial HQ, then
Move for both seats. General building selection HUD, full construction
material delivery UI, inventory/equipment and network authentication remain
unfinished; no complete remote match claim.


Protocol v8 requires a successful matching snapshot enqueue on the current
connection before any mutating Order/Placement; the remote client has always
waited for the verified snapshot. Connection generation changes and a later
mismatched fingerprint invalidate this gate. This is not authentication.


### Authority weather

Protocol v9 includes only the actual current server EnvironmentSample in the
atomic view projection. The local and remote renderers share the same light,
clear color, fog, wind and existing rain shader settings. No remote simulation
clock, forecast/RNG or generated audio. The opt-in
`veinbash_remote_environment_loopback` runs a real dedicated process and
remote view whose immutable authored climate fixture accelerates day/night;
it captures actual rainy day and night frames with real rain submissions
and requires different framebuffer content. The unchanged authored/v3/v4
two-client placement and Move diagnostics are also exercised. The existing
local environment smoke is registered with the opt-in GPU suite on the
smaller generated v4 seed 0 map to verify the common mapping. The dedicated
150-second test budget accommodates measured ~100-second single-thread
software GL for 126 actual paced draw starts; production remains capped
at 60 FPS and the existing general smoke deadline is unchanged.


### Contextual Attack, Stop and Haul

The same existing authoritative typed actor commands are used; protocol
remains v9. Right-click a currently visible hostile movable entity to
request Attack. The authored Stop hotkey submits Stop for the selected owned
actor; Shift-right-click appends an order using the existing native queue.
There is no local damage, action-animation prediction or hidden targeting.

Select an owned completed stock building to query its actual finite stock.
Ctrl-left-click that same building cycles to the next stocked authored
resource; the title reports the sampled quantity and authority tick.
Select an owned worker and Ctrl-right-click a distinct owned building or
unfinished site to request Haul of that sampled quantity. If no real source
quantity has arrived, or if source/destination ownership or capability is
invalid, no command is invented. The native Match checks current stock and
routes and performs actual delivery. The optional scan does not run ahead
of queued commands; an already-sent bounded read may finish first. The
window title distinguishes accepted intent from task completion. Full
inventory HUD, resource list editing, action animations and complete remote
gameplay remain unfinished.


The actual graphical two-seat smoke now chooses the moving actor through
the same view pick and queues the authored Stop hotkey through SDL events;
the server must acknowledge each Stop and publish its snapshot before the
capture succeeds. This verifies the actual input handler, not a local pose
change. The native context fixture separately verifies visible hostile and
physical stock-backed Haul without introducing a test RPC.


### Explicit connection endpoint

The main game's Connect address field is passed to the actual TCP client,
and the standalone viewer accepts `--address IP_OR_LOCALHOST --port N`.
Numeric IPv4/IPv6 and the exact localhost alias are accepted; no DNS names,
URIs, embedded ports or IPv6 scope IDs. The default is 127.0.0.1.
Non-loopback connections require the operator-provided trusted CA and
certificate verification identity (`--tls-ca`, `--tls-host`) plus the
private seat principal and ticket file (`--principal`, `--ticket-file`).
The verification identity is explicit and independent of the transport IP;
certificate verification never falls back to plaintext. The Connect menu
uses these same launch options and keeps the entered address on retry.
No public server hosting or internet reachability is implied.

## Independent network service

The graphical client owns a CPU-only service thread for the existing
`RemoteClient`, RPC, session and ECSDB projection decoder. Rendering never
polls sockets or waits for RPC completion. The service uses a bounded explicit
monotonic poll cadence independent of the configured snapshot period; strict
3000 ms RPC deadlines, version/content checks, mutation ownership, exactly-once
reconciliation and transport failure policy are unchanged.

The read-side has three reusable publication slots. The graphics thread pins
one complete snapshot until its next frame; another can be queued and the
worker builds in the free slot. Only accepted visible/owned rows, gear,
deposits, fog, environment and local bounded status/prediction are copied
on demand. A slot carrying the same ordinal reuses its arrays. The graphics
thread does not borrow decoder scratch, socket/TLS state or credentials.
It exchanges ownership briefly under a mutex which is not held during
rendering or frame array copies. Enqueue uses the existing bounded
`RemoteClient` intent queue and ownership checks, sharing a short lock with
the worker; the worker remains the sole socket owner. Same-ordinal local
replay refresh preserves immediate prediction before transmission. A newer
authority ordinal is reconciled on the next immutable frame, not mixed with
older presentation data. Close joins the worker before freeing frame storage.

The `--service-stall-smoke` diagnostic (standalone) intentionally pauses the
graphics thread longer than the RPC deadline after the real HQ intent while
the network worker continues servicing. It does not alter runtime timing,
server behavior or the deadline. The native service regression exercises real
local TCP/TLS with a held UI frame, actual pending Move and stock query, then
a genuine missing response which must still time out.
