# Authored damage response

A match may author `damage={types={...},profiles={...}}` as an immutable
authority source. Each type names independent bounded transfer factors for
global vitality, tissue function and mechanical joint integrity; they are
separate state dimensions, not summed energy. A profile is a set of unique
type shares totaling exactly one million integer units. There are no native
names for cutting, blunt, magical or other author-defined damage channels.

An actor prefab may author the optional immutable metadata component
`attack_damage_profile={key="..."}`. Combat resolves the key against the
selected match catalog once per prefab and stores a numeric ordinal. This
metadata remains in the immutable prefab, like appearance; it does not add
per-actor storage or a new saved ECS payload. The existing `Attack.damage`
component remains the sole magnitude, and its portable schema is unchanged.
Missing profile is the explicit legacy scalar compatibility (v1 anatomy uses
its original threshold, v2 tissue damage only). A present unknown profile,
missing catalog, incompatible prefab, incomplete shares, or typed attack
period shorter than the actual configured fixed step is rejected. This
first bounded typed implementation has one actual typed impact at most per
fixed tick; it does not silently clamp or batch multiple sub-step typed
attacks into one cut. Scalar-only legacy attack aggregation remains unchanged.

For each sorted committed impact, combat chooses one current present
regional target from the target's staged payload, resolves the immutable
profile exactly once, and stages its tissue and connection response. A
typed hit with authored anatomy but no remaining physical region is not
redirected to an absent limb; a target without anatomy still receives its
authored vitality response. Vitality is accumulated once per target and
written only by combat, after regional and ledger preflight. A fatal
critical-region result can cause death despite a small residual vitality
response. The established movement/ordinary corpse lifecycle remains the
single authority. A typed zero-vitality injury is valid.

The native fixtures use author-named blunt and severing responses, actual
combat orders, one observed committed impact, fatal tissue loss with an
intact head joint versus fatal mechanical separation with tissue still
intact, and exact save restoration. No protection layer or armor wear is
claimed here: the pure resolver's transmission callback is only a staging
contract for a future independent item-state transaction, not a way to
mutate live armor. No blood emission, decals, dropped head objects,
projectile simulation or remote custom anatomy projection is implied.
