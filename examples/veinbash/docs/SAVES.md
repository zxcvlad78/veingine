# Local single-player saves

In a real local match, open the developer console with the configured key
(default: grave/backtick). Use `save slot=campaign_1` to create a named
checkpoint. Existing slots are not overwritten. Use `save_overwrite
slot=campaign_1` only when intentionally replacing that named save.

Slot names are case-sensitive ASCII letters, digits, underscore and hyphen,
1–63 bytes. They are never arbitrary filesystem paths. The default directory
is the platform-private SDL preferences directory for Veingine/Veinbash,
child directory `saves` (authored in client.lua). `--save-dir <directory>`
selects another local directory explicitly. Diagnostics require an explicit
test directory. A pinned directory and no-symlink inode pin protect the
named file selection; the shared engine file writer uses atomic no-clobber
publication for creation and atomic replacement for explicit overwrite.

To restore: enter Singleplayer, select the same authored map, mods and
procedural seed, choose **Load save**, and choose the named file. The same
exact root authority source leases are fingerprinted and decoded. Incorrect
content, map, seed, unsupported format, corruption, malformed ledger or
invalid native state cannot publish a match. A failed launch returns to
the saved-games page with no live authority or audio/presentation binding.
A restored world rebuilds client rendering, audio anchors, fog, selection
and navigation caches from actual simulation components; local camera,
selection and settings are derived/not serialized.

The checkpoint contains stable identities, ECSDB-reflected component values
including mod-defined registered schemas, native owner and placement links,
terrain base costs, inventory/durability/deposit stock, active movement,
logistics/production/construction/recruitment/combat/order queue, environment
RNG and discovered fog history. Unknown attached simulation components,
unsupported legacy ledger composition, or invalid authoritative state fail
closed. No renderer, audio, local handle, flow-cache or presentation state
is serialized. CRC32C detects accidental corruption, not authenticity.
Session fingerprint covers exact four root authority entrypoint bytes and
selected map/mod/version/seed; it does not certify external transitive mod
dependencies or multiplayer protocol compatibility.

No in-match live replacement yet: startup loads before binding audio/render
systems so a playing client cannot hold stale pointers into a replaced
authority. No network save or remote arbitrary command access. These saves
are not a stable cross-version migration promise. Format versions that have
no reader are rejected. The UI lists actual local regular save files, not
fabricated entries; choosing file is explicit.
