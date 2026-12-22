#pragma once
#include "veingine/ui/types.hpp"
namespace veingine::ui {
// Public pointer capture primitive for custom controls. One call per stable nonzero ID per frame.
// First eligible control owns hover, a captured control remains held outside its rectangle.
struct UiInteraction {
    bool hovered, pressed, held, released, clicked;
};
UiInteraction ui_control(UiContext *, UiId, UiRect);
// Byte offsets at scalar boundaries for the focused text field, useful for client clipboard handling.
bool ui_text_selection(const UiContext *, UiId, size_t *first, size_t *last);
} // namespace veingine::ui
