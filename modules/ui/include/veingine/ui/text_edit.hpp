#pragma once
#include "veingine/ui/types.hpp"
namespace veingine::ui {
// Byte offsets at UTF-8 scalar boundaries. SIZE_MAX is the end on first use.
// This state holds editing geometry only; focus/capture belong to the router.
struct UiTextEditState {size_t cursor=SIZE_MAX,anchor=SIZE_MAX;float scroll{};};
enum class UiClipboardResult : uint8_t { None, Copied, Cut, Pasted, Empty, Unavailable, Failed };
struct UiEditResult {bool changed,submitted,focused;UiClipboardResult clipboard{};};
} // namespace veingine::ui
