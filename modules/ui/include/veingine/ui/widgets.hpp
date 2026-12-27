#pragma once
#include "veingine/ui/font.hpp"
#include "veingine/ui/text_edit.hpp"
#include "veingine/ui/types.hpp"

namespace veingine::ui {
// IDs must be stable/unique. First eligible overlapping control owns pointer input;
// order interactive controls front-to-back, or use nonoverlapping/clipped regions.
void ui_panel(UiContext *, UiRect);
void ui_label(UiContext *, UiRect, const UiFont &, const char *text);
bool ui_button(UiContext *, UiId, UiRect, const UiFont &, const char *label); // release over same ID
bool ui_checkbox(UiContext *, UiId, UiRect, const UiFont &, const char *label, bool *value);
bool ui_slider(UiContext *, UiId, UiRect, float min, float max, float *value); // drag, clamped
// Synchronize a retained keyboard target with the text widget before a
// frame. Zero clears focus; changing target resets cursor to end.
// Does not grant retained-tree keyboard permission; caller routes it.
UiStatus ui_text_focus(UiContext *,UiId,bool move_to_end=false);
// Identical editing semantics to ui_text_input, without draw commands.
// Call once in an open input frame with already-routed UiInput.
UiEditResult ui_text_input_update(UiContext *,UiId,UiRect,const UiFont &,char *,size_t);
UiEditResult ui_text_input_update(UiContext *,UiId,UiRect,const UiFont &,char *,size_t,UiTextHistory *);
// Caller-owned null-terminated UTF-8; cursor movement/editing at UTF-8 scalar boundaries.
UiEditResult ui_text_input(UiContext *, UiId, UiRect, const UiFont &, char *buffer, size_t capacity);
UiEditResult ui_text_input(UiContext *,UiId,UiRect,const UiFont &,char *,size_t,UiTextHistory *);
} // namespace veingine::ui
