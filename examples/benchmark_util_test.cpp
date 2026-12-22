#include "benchmark_util.hpp"
#include <stdio.h>
#include <stdlib.h>
using namespace veingine::examples;

static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "benchmark util: %s\n", label);
        exit(1);
    }
}
int main() {
    uint32_t value = 123;
    const char *invalid[]{nullptr, "",   "-1",         "-18446744073709551615", "+1", " 1",
                          "1 ",    "1a", "4294967296", "18446744073709551616"};
    for (const char *text : invalid)
        check(!bounded_decimal(text, UINT32_MAX, &value) && value == 123,
              "invalid decimal leaves out unchanged");
    check(!bounded_decimal("1001", 1000, &value) && value == 123, "upper bound");
    check(bounded_decimal("4294967295", UINT32_MAX, &value) && value == UINT32_MAX, "uint32 maximum");
    check(bounded_decimal("0000", 0, &value) && value == 0 && bounded_decimal("0003", 3, &value) &&
              value == 3,
          "zero and leading zero digits");
    check(!bounded_decimal("1", 1, nullptr), "null result rejected");
    uint64_t start{}, elapsed = UINT64_MAX;
    check(monotonic_ns(&start) && elapsed_ns(start, &elapsed), "valid monotonic interval");
    elapsed = 123;
    check(!elapsed_ns(UINT64_MAX, &elapsed) && elapsed == 123 && !monotonic_ns(nullptr),
          "negative interval rejected");
}
