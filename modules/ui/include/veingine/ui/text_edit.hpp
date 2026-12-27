#pragma once
#include "veingine/ui/types.hpp"
namespace veingine::ui {
// Byte offsets at UTF-8 scalar boundaries. SIZE_MAX is the end on first use.
// This state holds editing geometry only; focus/capture belong to the router.
struct UiTextEditState {size_t cursor=SIZE_MAX,anchor=SIZE_MAX;float scroll{};};
// Optional caller-owned history for one editable buffer. The explicit
// reserve owns only edit deltas, no second authoritative text. No allocation
// on edits/replay. Rebind/reset before externally replacing the buffer.
struct UiTextHistory;
struct UiTextHistoryStats {uint32_t undo,redo;size_t bytes,reserved_bytes;};
UiTextHistory *ui_text_history_create(uint32_t max_records,size_t max_bytes);
void ui_text_history_destroy(UiTextHistory *);
void ui_text_history_reset(UiTextHistory *);
UiTextHistoryStats ui_text_history_stats(const UiTextHistory *);
enum class UiHistoryResult : uint8_t { None, Recorded, Undone, Redone, Empty, Unavailable, Budget, Stale, Invalid };
enum class UiClipboardResult : uint8_t { None, Copied, Cut, Pasted, Empty, Unavailable, Failed };
struct UiEditResult {bool changed,submitted,focused;UiClipboardResult clipboard{};UiHistoryResult history{};};
} // namespace veingine::ui
