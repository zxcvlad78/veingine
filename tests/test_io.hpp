#pragma once
#include "simulation.hpp"
#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                                  \
            abort();                                                                                         \
        }                                                                                                    \
    } while (false)
inline FILE *fixture(const char *text) {
    FILE *f = tmpfile();
    CHECK(f);
    CHECK(fwrite(text, 1, strlen(text), f) == strlen(text));
    rewind(f);
    return f;
}
inline rts::Scenario scenario_from(const char *text) {
    FILE *f = fixture(text);
    try {
        auto s = rts::read_scenario(f);
        fclose(f);
        return s;
    } catch (...) {
        fclose(f);
        throw;
    }
}
inline rts::CombatRules rules_from(const char *path) {
    FILE *f = rts::open_file(path, "r");
    try {
        auto r = rts::read_combat_rules(f);
        fclose(f);
        return r;
    } catch (...) {
        fclose(f);
        throw;
    }
}
