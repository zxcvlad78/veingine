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
