# Local console extension

In the client configuration's `console.custom` list, a command declares its
`key`, `help`, `source` (relative Lua file) and optional `schema` (relative
Veingine SchemaFile, one descriptor). No schema means a command with no arguments.
The standard tab-separated `veingine-schema` file format is documented in
`docs/schema.md`; there is no second parser for console arguments.

Example: `inspect identity=18446744073709551615 label="Road warden"`.
Tab completes command names and field names using the same console registry.
All schema fields must be provided exactly once. Native field types are validated
through schema reflection; the restricted Lua callback receives canonical text
(e.g. u64 is never coerced to an imprecise Lua double). The callback must return
a boolean and optional output string. See `assets/console/inspect.*`.

The authored `fields`, `line_bytes`, `schema_source_bytes`, `lua_source_bytes`
and Lua memory/instruction/reference budgets bound startup and execution.
Malformed, over-limit, duplicate and incompatible definitions abort startup
rather than publishing a partial registry. AssetServer loads the schema and keeps
a lease throughout the read-only match phase; Lua source is copied temporarily,
released from AssetServer, compiled after the final startup mutations and freed.
The local console registry is destroyed before schema leases or the configuration.

The VM has no network, OS, file or authoritative world natives. Local command
registration is not network RPC registration. The restriction is not an OS
sandbox and custom scripts are trusted local content, not remotely supplied code.

## Local line editing

The optional authored `console.edit_history={records=64,bytes=16384}`
reserves a bounded text-delta history independently of the submitted command
history. Omit the table to disable edit undo/redo. Records range from 1 to 1024
and bytes from 1 to 1 MiB; these are admission limits, not implicit defaults.
Ctrl/Cmd+Z undoes a local text edit; Ctrl/Cmd+Shift+Z or Ctrl/Cmd+Y redoes it.
Tab completion and Up/Down command-history replacement clear the edit stack.
Submission also clears it: undo cannot rerun, undo or replay commands, Lua,
save actions or network messages. Keyboard editing stays local to the focused
console and never grants authority in the simulation. The text history does
not go into saves or replication.


## Retained scrollback (V305)

The authored scrollback_rows bounds the model ring and reusable retained
row pool. A monotonically increasing exclusive sequence identifies the
retained logical window; clear advances it and replaces the view with an
empty range. VirtualList maps oldest to newest; each changed row borrows
the original ring text, not a duplicate log or per-frame string. The core
ScrollPosition owns the viewport. The proportional sibling Scrollbar
supports thumb drag, track clicks, wheel, arrows, Home/End. Click the
command field to resume typing. Its Up/Down command
history and Tab completion work only with field focus; the rail cannot
execute or recall a command. New output auto-follows at the bottom;
inspecting older output preserves the available sequence anchor through
ring overwrite, and a submitted command follows its new output. Clear
removes all rows and scroll range. A captured rail gesture is invalidated
by a new log revision, with the current layout rebound before more input.
No new network/authority capabilities; line editing/IME behavior remains
the local focused TextField. Actual SDL/Mesa two-size smoke included
typed commands and saves/debug, not a claim of native OS IME parity.
