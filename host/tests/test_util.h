/*
 * test_util.h — Minimale Assertion-Makros für die CTest-Suite.
 *
 * Jede Testdatei hat ihr eigenes main():
 *   int main(void) { T_BEGIN; T_CHECK(...); T_END("test_name"); }
 * Exit 0 = grün, != 0 = rot (CTest wertet den Exit-Code aus).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LM_TEST_UTIL_H
#define LM_TEST_UTIL_H

#include <math.h>
#include <stdio.h>

#define T_BEGIN int _fails = 0

#define T_CHECK(cond, msg) do {                                   \
    if (!(cond)) {                                                \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, (msg));   \
        ++_fails;                                                 \
    }                                                            \
} while (0)

/* |a - b| <= tol */
#define T_NEAR(a, b, tol, msg) do {                                            \
    double _a = (double)(a), _b = (double)(b), _d = fabs(_a - _b);            \
    if (_d > (double)(tol)) {                                                  \
        printf("FAIL %s:%d: %s (|%g - %g| = %g > %g)\n",                       \
               __FILE__, __LINE__, (msg), _a, _b, _d, (double)(tol));         \
        ++_fails;                                                              \
    }                                                                         \
} while (0)

#define T_END(name) do {                                          \
    if (_fails == 0) { printf("%s OK\n", (name)); return 0; }     \
    printf("%s: %d failure(s)\n", (name), _fails);                \
    return 1;                                                     \
} while (0)

#endif /* LM_TEST_UTIL_H */
