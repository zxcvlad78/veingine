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
