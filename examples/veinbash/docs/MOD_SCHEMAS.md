# Data-defined mod components

A map or mod in `session_catalog.lua` can optionally declare a `schemas`
array of canonical relative asset keys, for example:

```lua
schemas={"mods/ash/skills.schema","mods/ash/markers.schema"}
```

The dependency-resolved map and selected mods contribute one sorted set of
schema file keys. A duplicated file key is a conflict, not a silent override;
duplicate component identities also fail the shared registry. No schema
directories are scanned. The technical selected-file cap is 256, shared
between client and dedicated server; each file can declare many components
within the authored/engine memory and ECS configuration budgets.

A `.schema` file is the engine's existing tab-separated SchemaFile format.
It is data, not executable Lua. A format-v2 example (real tab separators):

```text
veingine-schema	2
component	ash.marked	Marked	archetype	optional
require	ash.skill
end
component	ash.skill	Skill	sparse	optional
field	score	Score	f32	0
field	rank	Rank	u32	7
end
```

A Lua prefab can include `["ash.marked"]={}` to have ECS insert the
required custom component with its schema defaults. Explicit
`["ash.skill"]={score=3.25}` overrides the default score without duplicating
the dependency graph. Mod schemas may require other custom schemas only.
They cannot implicitly create native abilities such as Motion or Footprint:
those have their own explicit prefab capability validation. Missing targets,
duplicates, cycles and invalid values reject startup instead of publishing a
partially initialized world.

Local menu and dedicated-server startup use the same schema asset loader,
exact bytes and shared ECSDB serialization. Selected schema files' immutable
descriptors remain pinned throughout the match; reload requires a new
session. Even a source-byte change that does not alter values invalidates
an older matching save/session contract. Existing no-schema fingerprints
are unchanged. `.schema` files participate in the runtime package manifest.

The local mod-selection workflow is supported. Remote map schemas participate
in the exact existing authority compatibility check; arbitrary custom
component values are not automatically replicated and active selected
remote mods remain explicitly refused until real mod negotiation exists.
Data-defined fields do not create native gameplay behavior automatically.

See the actual integration fixture under `tests/schema_session` and the
`veinbash_schema_runtime_smoke` test for examples of local menu selection,
required custom state, operator save/load and exact TCP mismatch rejection.
