#pragma once
#include "veingine/ui/text_edit.hpp"
namespace veingine::ui::detail {
struct HistoryBatch {UiTextHistory *history;bool admitted{};};
// Called only for a real, validated changed span. The removal is copied
// before mutation, the actual filtered insertion and final geometry after.
UiHistoryResult history_begin(HistoryBatch &,const char *,size_t cap,size_t length,
                              size_t first,size_t removed,size_t inserted,const UiTextEditState &before);
void history_end(HistoryBatch &,UiHistoryResult,const char *,const UiTextEditState &after);
// Synchronize the binding once after all actual mutations in this input.
void history_finish(HistoryBatch &,const char *,size_t length);
UiHistoryResult history_replay(UiTextHistory *,char *,size_t cap,size_t &length,UiTextEditState &,bool redo);
}
