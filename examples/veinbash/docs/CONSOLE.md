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
