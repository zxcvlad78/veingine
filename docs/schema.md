# Project component schemas (veingine::schema)

Independent CMake module `modules/schema`; public `<veingine/schema/schema.hpp>`. The editor calls the same engine API as a runtime client.

The engine schema module accepts a UTF-8, tab-separated schema file. Its first non-empty/non-comment line is `veingine-schema<TAB>1`. Lines beginning with `#` and empty lines are ignored; LF and CRLF are accepted. No escaping, executable code, or inline comments. Spaces within labels/default text are preserved; keys contain ASCII letters, digits, dot, underscore or hyphen and must be unique within their scope.

```text
veingine-schema	1
component	health	Health	archetype	optional
field	current	Current	f32	100
field	maximum	Maximum	f32	100
end
```

- A component declares key, display label, ECS storage (`archetype` or `sparse`) and whether it is `required` or `optional`. Required means the descriptor marks it non-removable in the editor; this is not an implicit runtime ECS dependency. An optional sixth component column is a positive uint32 semantic version (default 1).
- Each field declares key, label, type, default. Supported types: `f32`, `f64`, `i32`, `u32`, `i64`, `u64`, `boolean`, `text:N`, `asset:KIND:N`. Asset reference storage is the same bounded text payload but has a stable resource-kind key and permits only normalized relative UTF-8 paths (no parent/dot segments, backslashes, colon, absolute/trailing/repeated slashes; empty means unassigned). The kind is affinity metadata, not a loaded asset ID. The editor only assigns from a catalog when a kind has a registered validation loader; currently mesh. Unknown types may be authored as portable references, but the editor has no validation adapter for them. Change the semantic schema version for incompatible kind or meaning changes; the V3 wire signature remains the scalar layout + semantic version, preserving old documents. Text capacity N is in bytes including NUL. Empty text uses a final tab and no value.
- A component with no fields is a zero-size tag with alignment 1. Scalar fields are naturally aligned, layouts rounded up to component alignment, padding zeroed. No native class construction, pointer fields, or executable code.
- Numeric values are strict decimal ASCII, optional sign (no minus for unsigned), exponent/decimal point only for floats; finite values only. Float output is locale-independent round-trip precision, including representable subnormals. Boolean values are exactly `true` or `false`. Labels/text must be valid single-line UTF-8 without control characters.
- SchemaFile owns its descriptors, strings and default bytes until destruction. Component descriptors are readonly; use copied default bytes when adding to ECS. Native descriptors can use the same schema API after validation. The property API takes a caller-owned component pointer; validate descriptor layout and storage before invoking it. Failed parsing/formatting leaves destination unchanged.
- Untrusted file input is limited to 1 MiB and aggregate calculated default storage to 16 MiB. Layout arithmetic is checked; duplicate keys, overlapping native fields, malformed UTF-8 and non-regular files (including FIFOs) are rejected. Entire file must validate before publication.
- The example in `editor/assets/project.schema` is authored project data. Types, keys and defaults can be changed without recompiling the engine/editor.

### Authored source ownership boundary

The SchemaFile representation and cold TSV/file/AssetServer loader live in
`schema_file.cpp`. Native descriptor checks, scalar property operations
and portable codec live in `schema.cpp`. Only exact scalar width, key and
decimal lexical primitives are shared through a small private internal-linkage
header. File storage/alignment and source limits remain the parser's
responsibility; the parser calls the existing common Schema/property
validation rather than maintaining another semantic implementation.
This does not change public headers, schema format, required-edge policy
or AssetServer lease ownership. Actual direct-path and heap decode,
rooted/memory and packaged AssetServer routes produce matching native
descriptors, signature and 40 canonical default bytes in the reference
fixture; the packed source was read after deleting its original file.

### Native validator failure contract

Native `Schema::validate` callbacks are trusted, pure invariants. A C++
exception is now treated the same as a false validation result in the common
descriptor, default and native-value validation path. Aligned temporary zero
defaults are released on rejection even when the callback throws. Canonical
full/selected-field encoding rejects before writing wire bytes; registry and
ECSDB callers receive their existing invalid result and retain their normal
transaction/rollback semantics. The callback type and wire formats are unchanged.

Validation catches ordinary C++ exceptions only. It does not sandbox native
code, repair bad pointers, or reverse side effects of a callback that violates
the purity contract. Primitive and alignment checks still precede native
value validation.

### Asset-backed custom ECS components
A ready schema asset can be pinned with `asset_pin_ready` (an additional
reference which blocks reload until `asset_unpin`). `schema_bundle_pin`
uses the shared atomic `asset_pin_ready_many` lease API for the selected
SchemaFile tag on the AssetServer owner thread,
checks the shared canonical registry and exposes their existing immutable
descriptor graph. It retains each exact pin and the corresponding immutable
SchemaFile pointer. Registration reads the pinned files directly instead
of looking up mutable AssetServer slots on each requirement pass. Independent
caller-owned ECS worlds may register from the same immutable bundle in
parallel, including while the AssetServer owner uses unrelated resources.
The caller must keep both the bundle and server alive and must not destroy
or unpin their dependencies during those reads.

Destroy all consumers, registries and worlds before releasing the bundle.
A foreign-thread or reentrant `schema_bundle_pin` / `schema_bundle_destroy`
returns ASSET_BUSY before acquiring or losing any pin. In particular, BUSY
on destroy leaves the bundle valid for retry on the owner. An admitted
owner destroy delegates to `asset_unpin_many` (reverse order), attempts
every exact pin and consumes the bundle, reporting
the first unpin failure (unexpected under the ownership contract); do not
retry the consumed bundle. A null bundle is a successful no-op. A server
with a pinned bundle refuses destruction (ASSET_BUSY). For a canceled
startup decoder that may still borrow the bundle, call
`asset_server_quiesce` to join workers without destroying residents,
then release the Content consumer and bundle normally before destroying
the server. The old exceptional metadata-only discard-after-destroy
function is removed; there is no alternate post-destruction ownership
route. Veinbash session release preserves its live bundle on BUSY.
This is not a second schema database. Ordinary retain alone does **not**
prevent reload.

For insertion-time ECS dependencies, authors may opt into format
`veingine-schema<TAB>2` and add a line inside a component:
`require<TAB>target.component.key`. The loader must explicitly set
`SchemaFileLimits.max_requirements` to a nonzero budget. Legacy editor and
argument-schema consumers default to zero and reject files with edges instead
of silently ignoring them. The component declaration's existing `required`
column is the editor removal policy, not an insertion-time dependency.
The shared `schema_bundle_register_combined` resolves file-authored edges
and trusted native specs together with atomic ECS registration. Custom-to-native
requirements are rejected by default unless the project explicitly opts in
and validates their gameplay capabilities. An unknown
target, duplicate edge, invalid default or cycle rejects the candidate.
Target defaults are exactly the target schema's defaults. Native behavior
is not inferred from custom field names. A game must include exact source
bytes in session identity, and must actually register this graph before
spawning; the portable field wire signature alone excludes source defaults.
