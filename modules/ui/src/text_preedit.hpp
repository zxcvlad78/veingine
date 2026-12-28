#pragma once
#include "veingine/ui/context.hpp"
namespace veingine::ui {
namespace detail {
// One router-owned optional buffer, not a component/second committed text.
struct Preedit {
    char *storage{};
    size_t capacity{},length{},caret{},selection_end{};
};
enum class PreeditResult : uint8_t { unchanged,updated,cleared,rejected };
void preedit_clear(Preedit &);
PreeditResult preedit_update(Preedit &,const UiPreeditEvent &);
// Router-level cancellation and dispatch preparation. The focus owner
// decides whether a text field was focused before this event.
void preedit_route(Preedit &,UiInput &,bool text_focused);
}
}
