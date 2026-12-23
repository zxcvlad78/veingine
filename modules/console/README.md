# Console core

Independent CPU-only command line registry. It borrows immutable schemas and command
metadata and owns bounded parser scratch, a sorted command table and optional history.
The frontend owns key binding, text editing, focus, scrollback and rendering; this
module neither knows SDL/UI nor owns another copy of game authority.

Register a native command with its existing schema and free callback. Example input:

```
custom.echo enabled=true text="two words" gain=0.25 number=18446744073709551615
```

All reflected fields must be explicit, in any order. Quoted values support `\"` and
`\\`. Unknown/duplicate/missing fields, invalid primitive values and native domain
validation failure cause no callback. A null schema means no fields. The trusted
application passes capability bits separately; text cannot elevate permissions.
Help and completion expose only descriptors visible to that caller. Completion
returns original property descriptors, not duplicated type descriptions.
No shell invocation, script compilation or remote command authority in the parser.
Callbacks must not reenter, throw or mutate supplied input/output aliases. History
stores successful opt-in lines only, newest first; don't opt in sensitive commands.
Input/output must not overlap. The console itself allocates only at creation and
schema registration (the shared schema parser may acquire locale state for floats).

The local Lua adapter is separate from the parser, owns a dedicated restricted
LuaJIT VM and reuses `script_load_ref`/`script_call_ref`. A trusted application
loader registers chunks returning a function(args) -> boolean, optional string.
The args table contains the shared schema's exact canonical text, preserving
64-bit integers. `allow_local_eval` is explicit and off by default; when enabled,
local chunks can emit bounded `console_print(...)` output. This VM has no native
world/file/network calls, FFI or system shell. Restricted Lua is an instruction
and memory quota, not an OS-level sandbox. Never expose eval through networking.
Destroy the core console before its associated Lua adapter, which owns callbacks.
Game or server commands must use authenticated typed requests and existing
simulation authority; registration here does not grant game privileges.
