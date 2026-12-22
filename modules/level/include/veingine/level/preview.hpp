#pragma once
#include "veingine/level/document.hpp"

namespace veingine::level {
struct Preview;
enum class PreviewResult {
    unavailable,       // Invalid/stale snapshot or unsafe candidate, visitor not called.
    completed,         // Visitor succeeded and original derived values restored.
    visitor_failed,    // Visitor returned false; original derived values restored.
    restoration_failed // Contract violated (world/affected entities changed).
};
using PreviewVisitor = bool (*)(void *);

// Owner-thread, bounded reusable scratch. The document is not owned.
Preview *preview_create(uint32_t max_objects);
void preview_destroy(Preview *);
// Capture the selected subtree in parent-first order. No document mutation.
bool preview_begin(Preview *, Document *, ObjectId);
// Compute all candidate globals, publish them only during visitor, then restore
// original byte-identical globals even if visitor fails. Document mutations,
// destruction, nested previews and structural ECS APIs are blocked during
// the visitor. The visitor must not throw, directly mutate affected components,
// unlock/destroy the borrowed ECS world, or otherwise violate its ownership.
// Local Transforms, hierarchy, revision and history are never changed here.
PreviewResult preview_apply(Preview *, Document *, const scene::Transform &, PreviewVisitor, void *user);

} // namespace veingine::level
