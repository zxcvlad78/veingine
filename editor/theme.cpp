#include "theme.hpp"
#include "veingine/ui/font.hpp"
#include "veingine/assets/file.hpp"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace veingine::editor {
namespace {
// Theme source is small text; cap input and metric magnitude for the parser and layout.
constexpr size_t max_source_bytes = 16 * 1024;
constexpr double max_metric = 4096;
struct Slice {
    const char *data;
    size_t size;
};
struct ColorField {
    const char *key;
    ui::UiColor ThemePalette::*member;
};
struct MetricField {
    const char *key;
    float ThemeMetrics::*member;
    bool positive;
};
constexpr ColorField colors[] = {
    {"background", &ThemePalette::background},
    {"header", &ThemePalette::header},
    {"sidebar", &ThemePalette::sidebar},
    {"content", &ThemePalette::content},
    {"card", &ThemePalette::card},
    {"control", &ThemePalette::control},
    {"hover", &ThemePalette::hover},
    {"pressed", &ThemePalette::pressed},
    {"selected", &ThemePalette::selected},
    {"accent", &ThemePalette::accent},
    {"accent_text", &ThemePalette::accent_text},
    {"text", &ThemePalette::text},
    {"muted", &ThemePalette::muted},
    {"border", &ThemePalette::border},
    {"viewport", &ThemePalette::viewport},
    {"grid", &ThemePalette::grid},
    {"axis", &ThemePalette::axis},
    {"axis_x", &ThemePalette::axis_x},
    {"axis_y", &ThemePalette::axis_y},
    {"axis_z", &ThemePalette::axis_z},
};
constexpr MetricField metrics[] = {
    {"radius", &ThemeMetrics::radius, false},
    {"spacing", &ThemeMetrics::spacing, false},
    {"padding", &ThemeMetrics::padding, false},
    {"row_height", &ThemeMetrics::row_height, true},
    {"header_height", &ThemeMetrics::header_height, true},
    {"font_size", &ThemeMetrics::font_size, true},
    {"border_width", &ThemeMetrics::border_width, false},
};
constexpr size_t color_count = sizeof(colors) / sizeof(colors[0]);
constexpr size_t metric_count = sizeof(metrics) / sizeof(metrics[0]);
constexpr size_t field_count = 1 + color_count + metric_count; // name, colors, metrics
static_assert(field_count < 64);
static bool fail(ThemeError *error, uint32_t line, const char *reason, const char *key = nullptr) {
    if (error) {
        error->line = line;
        if (key)
            snprintf(error->message, sizeof(error->message), "%s: %s", reason, key);
        else
            snprintf(error->message, sizeof(error->message), "%s", reason);
    }
    return false;
}
static bool whitespace(char c) { return c == ' ' || c == '\t' || c == '\r'; }
static Slice trim(Slice text) {
    while (text.size && whitespace(*text.data)) {
        ++text.data;
        --text.size;
    }
    while (text.size && whitespace(text.data[text.size - 1]))
        --text.size;
    return text;
}
static bool equal(Slice key, const char *expected) {
    size_t n = strlen(expected);
    return key.size == n && !memcmp(key.data, expected, n);
}
static bool mark(uint64_t &seen, size_t index) {
    uint64_t bit = UINT64_C(1) << index;
    if (seen & bit)
        return false;
    seen |= bit;
    return true;
}
static bool parse_name(Slice value, char (&name)[64]) {
    if (!value.size || value.size >= sizeof(name))
        return false;
    for (size_t i = 0; i < value.size;) {
        size_t begin = i;
        uint32_t cp = ui::ui_utf8_next(value.data, value.size, &i);
        if (cp < 32 || (cp >= 127 && cp <= 159) || (cp == 0xfffd && i - begin == 1))
            return false;
    }
    memcpy(name, value.data, value.size);
    name[value.size] = '\0';
    return true;
}
static int hex(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}
static bool parse_color(Slice value, ui::UiColor &out) {
    if ((value.size != 7 && value.size != 9) || value.data[0] != '#')
        return false;
    float channels[4]{0, 0, 0, 1};
    for (size_t i = 0; i < (value.size - 1) / 2; ++i) {
        int a = hex(value.data[1 + i * 2]), b = hex(value.data[2 + i * 2]);
        if (a < 0 || b < 0)
            return false;
        channels[i] = float(a * 16 + b) / 255.0f;
    }
    out = {channels[0], channels[1], channels[2], channels[3]};
    return true;
}
static bool digit(char c) { return c >= '0' && c <= '9'; }
// Locale independent; no signs, exponent, NaN, infinity, or trailing tokens.
static bool parse_metric(Slice value, bool positive, float &out) {
    if (!value.size || !digit(value.data[0]))
        return false;
    size_t i = 0;
    double n = 0;
    while (i < value.size && digit(value.data[i])) {
        n = n * 10 + value.data[i++] - '0';
        if (n > max_metric)
            return false;
    }
    if (i < value.size && value.data[i] == '.') {
        ++i;
        if (i == value.size || !digit(value.data[i]))
            return false;
        double place = .1;
        while (i < value.size && digit(value.data[i])) {
            n += (value.data[i++] - '0') * place;
            place *= .1;
        }
    }
    if (i != value.size || n > max_metric || (positive && float(n) <= 0))
        return false;
    out = float(n);
    return true;
}
static bool entry(Slice key, Slice value, Theme &theme, uint64_t &seen, uint32_t line, ThemeError *error) {
    if (equal(key, "name")) {
        if (!mark(seen, 0))
            return fail(error, line, "duplicate key", "name");
        return parse_name(value, theme.name) || fail(error, line, "invalid UTF-8 theme name");
    }
    for (size_t i = 0; i < color_count; ++i) {
        const auto &field = colors[i];
        if (equal(key, field.key)) {
            if (!mark(seen, 1 + i))
                return fail(error, line, "duplicate key", field.key);
            return parse_color(value, theme.palette.*field.member) ||
                   fail(error, line, "invalid color", field.key);
        }
    }
    for (size_t i = 0; i < metric_count; ++i) {
        const auto &field = metrics[i];
        if (equal(key, field.key)) {
            if (!mark(seen, 1 + color_count + i))
                return fail(error, line, "duplicate key", field.key);
            return parse_metric(value, field.positive, theme.metrics.*field.member) ||
                   fail(error, line, "invalid metric", field.key);
        }
    }
    return fail(error, line, "unknown theme key");
}
} // namespace
bool theme_parse(const char *source, size_t bytes, Theme *out, ThemeError *error) {
    if (!out || !source || !bytes || bytes > max_source_bytes)
        return fail(error, 0, "invalid theme source or size");
    if (memchr(source, 0, bytes))
        return fail(error, 0, "embedded NUL in theme");
    Theme parsed{};
    uint64_t seen = 0;
    uint32_t line = 0;
    for (size_t offset = 0; offset < bytes;) {
        ++line;
        size_t end = offset;
        while (end < bytes && source[end] != '\n')
            ++end;
        Slice text = trim({source + offset, end - offset});
        offset = end + (end < bytes);
        if (!text.size || text.data[0] == '#' || text.data[0] == ';')
            continue;
        const char *equals = static_cast<const char *>(memchr(text.data, '=', text.size));
        if (!equals)
            return fail(error, line, "expected key = value");
        const size_t key_bytes = size_t(equals - text.data);
        Slice key = trim({text.data, key_bytes});
        Slice value = trim({equals + 1, text.size - key_bytes - 1});
        if (!entry(key, value, parsed, seen, line, error))
            return false;
    }
    if (seen != (UINT64_C(1) << field_count) - 1) {
        if (!(seen & 1))
            return fail(error, 0, "missing required key", "name");
        for (size_t i = 0; i < color_count; ++i)
            if (!(seen & (UINT64_C(1) << (1 + i))))
                return fail(error, 0, "missing required key", colors[i].key);
        for (size_t i = 0; i < metric_count; ++i)
            if (!(seen & (UINT64_C(1) << (1 + color_count + i))))
                return fail(error, 0, "missing required key", metrics[i].key);
    }
    if (parsed.metrics.row_height < parsed.metrics.font_size ||
        parsed.metrics.header_height < parsed.metrics.font_size)
        return fail(error, 0, "row/header height must fit font size");
    *out = parsed;
    if (error)
        *error = {};
    return true;
}
bool theme_load(const char *path, Theme *out, ThemeError *error) {
    if (!path || !out)
        return fail(error, 0, "invalid theme path/output");
    const int fd = assets::open_regular_readonly(path);
    if (fd < 0)
        return fail(error, 0, "cannot open theme file");
    struct stat info{};
    if (fstat(fd, &info) || !S_ISREG(info.st_mode) || info.st_size <= 0 ||
        uint64_t(info.st_size) > max_source_bytes) {
        close(fd);
        return fail(error, 0, "theme must be a bounded regular file");
    }
    FILE *f = fdopen(fd, "rb");
    if (!f) {
        close(fd);
        return fail(error, 0, "cannot open theme stream");
    }
    char data[max_source_bytes + 1];
    size_t count = fread(data, 1, sizeof(data), f);
    bool io_ok = !ferror(f);
    if (fclose(f) != 0)
        io_ok = false;
    if (!io_ok)
        return fail(error, 0, "cannot read theme file");
    return theme_parse(data, count, out, error);
}
ui::UiStyle theme_ui_style(const Theme &theme) {
    const auto &p = theme.palette;
    const auto &m = theme.metrics;
    return {p.card, p.control, p.hover,   p.pressed,      p.border,
            p.text, p.accent,  m.padding, m.border_width, m.spacing};
}
} // namespace veingine::editor
