#pragma once
#include "veingine/schema/schema.hpp"
namespace veingine::console {
struct Console;
struct Config {
    uint32_t max_commands, max_fields, history_entries;
    size_t max_line_bytes, max_native_bytes, native_alignment;
};
enum Status : uint8_t { OK, INVALID, LIMIT, DUPLICATE, UNKNOWN, DENIED, ARGUMENTS, FAILED };
// Trusted application-provided native callback. Payload is immutable, aligned,
// temporary and may not escape the callback. Return false on application
// rejection. Output capacity is caller-provided, including NUL. No reentry.
using Execute = bool (*)(void *,const void *,char *,size_t);
struct Command {
    const char *key,*help;
    const schema::Schema *arguments; // null for zero arguments
    uint64_t required;
    Execute execute;
    void *context;
    bool remember;
};
// Single owner thread. Explicit bounded allocations, no per-line allocation
// in the console itself. Descriptor strings/schema/context are borrowed and
// must stay alive and immutable until destroy. Do not copy a live console.
Console *console_create(Config);
void console_destroy(Console *);
Status console_register(Console *,const Command &);
// `key field=value field="quoted value"`; all schema fields are required.
// Permissions must come from the trusted local application, never input text.
// Input/output must not overlap. Output cleared on entry. Only successful opt-in commands enter history.
Status console_execute(Console *,const char *line,size_t length,uint64_t permissions,char *output,size_t capacity);
// Sorted visible commands: exact permission filter shared with execute.
// Borrowed descriptor until next registration/destroy. Empty prefix lists help.
uint32_t console_complete(const Console *,const char *prefix,size_t length,uint64_t permissions,const Command **out,uint32_t capacity);
// Completion of a named command's original typed schema fields, same permissions.
uint32_t console_complete_fields(const Console *,const char *key,const char *prefix,size_t length,uint64_t permissions,const schema::Property **out,uint32_t capacity);
uint32_t console_history_count(const Console *);
// Newest first; borrowed until next successful remembered command/destroy.
const char *console_history(const Console *,uint32_t newest_index);
} // namespace veingine::console
