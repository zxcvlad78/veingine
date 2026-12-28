#pragma once
#include "content/console_settings.hpp"
#include <stddef.h>
#include "veingine/console/console.hpp"
namespace veingine::examples::veinbash::client {
struct ConsoleModel;
using ConsoleStatusProbe=bool (*)(void *,char *,size_t);
ConsoleModel *console_model_create(const ConsoleSettings &,ConsoleStatusProbe,void *);
bool console_model_register_local(ConsoleModel *,const char *key,const char *help,veingine::console::Execute,void *,const schema::Schema *arguments=nullptr);
bool console_model_register(ConsoleModel *,const ConsoleCommandAsset &,const schema::Schema *,const char *,size_t);
void console_model_destroy(ConsoleModel *);
char *console_model_line(ConsoleModel *);
size_t console_model_line_capacity(const ConsoleModel *);
void console_model_changed(ConsoleModel *); // abandon recalled history position
bool console_model_submit(ConsoleModel *);
bool console_model_history(ConsoleModel *,bool older);
bool console_model_complete(ConsoleModel *);
// Exclusive monotonic output sequence; retained logical identities are
// [next-count, next). Clear advances the sequence, never reuses a row ID.
struct ConsoleRows {uint64_t next{};uint32_t count{};};
ConsoleRows console_model_window(const ConsoleModel *);
uint32_t console_model_rows(const ConsoleModel *);
const char *console_model_row(const ConsoleModel *,uint32_t newest_index);
void console_model_log(ConsoleModel *,const char *);
}
