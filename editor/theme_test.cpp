#include "theme.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace veingine::editor;

static void check(bool valid, const char *why) {
    if (!valid) {
        fprintf(stderr, "editor theme: %s\n", why);
        exit(1);
    }
}
static bool equal(veingine::ui::UiColor a, veingine::ui::UiColor b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}
static float linear(float s) { return s <= .04045f ? s / 12.92f : powf((s + .055f) / 1.055f, 2.4f); }
static float luminance(veingine::ui::UiColor c) {
    return .2126f * linear(c.r) + .7152f * linear(c.g) + .0722f * linear(c.b);
}
static float contrast(veingine::ui::UiColor a, veingine::ui::UiColor b) {
    const float x = luminance(a), y = luminance(b);
    return (fmaxf(x, y) + .05f) / (fminf(x, y) + .05f);
}
static size_t read_source(const char *path, char *out, size_t capacity) {
    FILE *f = fopen(path, "rb");
    check(f != nullptr, "open fixture");
    size_t count = fread(out, 1, capacity - 1, f);
    check(!ferror(f) && feof(f) && fclose(f) == 0, "read fixture");
    out[count] = 0;
    return count;
}
static size_t replace_value(const char *src, const char *key, const char *replacement, char *out,
                            size_t capacity) {
    char marker[80]{};
    const int written = snprintf(marker, sizeof(marker), "\n%s = ", key);
    check(written > 0 && size_t(written) < sizeof(marker), "valid fixture key");
    const char *value = strstr(src, marker);
    check(value != nullptr, "fixture key exists");
    value += written;
    const char *end = strchr(value, '\n');
    check(end != nullptr, "fixture line ends with newline");
    const size_t prefix = size_t(value - src), n = strlen(replacement), tail = strlen(end);
    check(prefix + n + tail < capacity, "mutation fits");
    memcpy(out, src, prefix);
    memcpy(out + prefix, replacement, n);
    memcpy(out + prefix + n, end, tail + 1);
    return prefix + n + tail;
}
static void rejected(const char *source, size_t bytes, Theme &theme) {
    unsigned char before[sizeof(Theme)];
    memcpy(before, &theme, sizeof(theme));
    ThemeError error{};
    check(!theme_parse(source, bytes, &theme, &error) && error.message[0], "malformed theme must fail");
    check(!memcmp(before, &theme, sizeof(theme)), "failed parse must preserve previous theme");
}
int main(int argc, char **argv) {
    check(argc == 4, "expected light, dark and high-contrast fixture paths");
    Theme light{}, dark{}, high{};
    ThemeError error{};
    check(theme_load(argv[1], &light, &error), error.message);
    check(theme_load(argv[2], &dark, &error), error.message);
    check(theme_load(argv[3], &high, &error), error.message);
    check(strcmp(light.name, dark.name) && strcmp(dark.name, high.name), "distinct authored theme names");
    check(luminance(light.palette.background) > luminance(dark.palette.background),
          "distinct palette polarity");
    check(high.metrics.border_width > light.metrics.border_width &&
              high.metrics.font_size > light.metrics.font_size,
          "high contrast layout metrics");
    const Theme *themes[] = {&light, &dark, &high};
    for (const Theme *theme : themes) {
        const auto &p = theme->palette;
        check(contrast(p.text, p.background) >= 4.5f && contrast(p.accent_text, p.accent) >= 4.5f &&
                  contrast(p.text, p.selected) >= 4.5f,
              "readable text and accent pair");
    }
    check(contrast(high.palette.text, high.palette.control) >= 7 &&
              contrast(high.palette.muted, high.palette.background) >= 7,
          "high contrast readability");
    auto style = theme_ui_style(dark);
    check(equal(style.panel, dark.palette.card) && equal(style.normal, dark.palette.control) &&
              equal(style.hover, dark.palette.hover) && equal(style.active, dark.palette.pressed) &&
              equal(style.border, dark.palette.border) && equal(style.text, dark.palette.text) &&
              equal(style.accent, dark.palette.accent) && style.padding == dark.metrics.padding &&
              style.border_width == dark.metrics.border_width && style.spacing == dark.metrics.spacing,
          "palette/metric mapping");
    char source[16385], changed[16385];
    size_t bytes = read_source(argv[1], source, sizeof(source));
    Theme current = dark;
    check(theme_parse(source, bytes, &current, &error) &&
              equal(current.palette.background, light.palette.background) && !error.message[0] && !error.line,
          "parse complete theme");
    size_t n = replace_value(source, "name", "Моя тема", changed, sizeof(changed));
    check(theme_parse(changed, n, &current, &error) && !strcmp(current.name, "Моя тема"),
          "UTF-8 custom name");
    n = replace_value(source, "header", "#10203080", changed, sizeof(changed));
    check(theme_parse(changed, n, &current, &error) &&
              fabsf(current.palette.header.a - 128.f / 255.f) < 1e-6f,
          "explicit RGBA color");
    n = replace_value(source, "spacing", "5.5", changed, sizeof(changed));
    check(theme_parse(changed, n, &current, &error) && current.metrics.spacing == 5.5f, "fractional metric");
    rejected(source, 1, current);
    rejected(source, 0, current);
    const char *invalid_colors[] = {"#123", "#FFFFFFF", "#FFGGFF", "red", "#112233 trailing"};
    for (const char *v : invalid_colors)
        rejected(changed, replace_value(source, "header", v, changed, sizeof(changed)), current);
    const char *invalid_metrics[] = {"nan", "inf", "-1", "4097", "2.5.1", "2e2", "1,5", "1.", "0"};
    for (const char *v : invalid_metrics)
        rejected(changed, replace_value(source, "font_size", v, changed, sizeof(changed)), current);
    rejected(changed, replace_value(source, "header_height", "1", changed, sizeof(changed)), current);
    rejected(changed, replace_value(source, "name", "\xc0\x80", changed, sizeof(changed)), current);
    memcpy(changed, source, bytes + 1);
    changed[bytes / 2] = 0;
    rejected(changed, bytes, current);
    const char *suffixes[] = {"\nname = duplicate\n", "\nunknown = 1\n", "\nheader = #000000\n",
                              "\nno equals\n"};
    for (const char *suffix : suffixes) {
        n = strlen(suffix);
        check(bytes + n < sizeof(changed), "suffix fits");
        memcpy(changed, source, bytes);
        memcpy(changed + bytes, suffix, n);
        rejected(changed, bytes + n, current);
    }
    memset(changed, ' ', sizeof(changed));
    rejected(changed, sizeof(changed), current);
    unsigned char before[sizeof(Theme)];
    memcpy(before, &current, sizeof(current));
    check(!theme_load(nullptr, &current, &error) && !memcmp(before, &current, sizeof(current)),
          "I/O failure transactional");
    char dir[] = "/tmp/veingine-theme-XXXXXX";
    check(mkdtemp(dir) != nullptr, "temporary theme fixture directory");
    char fifo[128]{};
    snprintf(fifo, sizeof(fifo), "%s/blocked.theme", dir);
    check(mkfifo(fifo, 0600) == 0, "FIFO fixture");
    check(!theme_load(fifo, &current, &error) && !memcmp(before, &current, sizeof(current)),
          "FIFO theme rejected without blocking");
    check(!theme_load("/dev/null", &current, &error) && !memcmp(before, &current, sizeof(current)),
          "device theme rejected without opening for data");
    char link[128]{};
    snprintf(link, sizeof(link), "%s/light.theme", dir);
    check(symlink(argv[1], link) == 0 && theme_load(link, &current, &error) &&
              !strcmp(current.name, light.name), "caller-chosen regular file symlink");
    unlink(link);
    unlink(fifo);
    rmdir(dir);
    puts("complete themed palettes, readable contrast and strict transactional parsing passed");
}
