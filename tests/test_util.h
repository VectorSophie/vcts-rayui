/* Minimal test harness: counts checks, prints failures with file:line, exits non-zero on any failure. */
#ifndef RAYUI_TEST_UTIL_H
#define RAYUI_TEST_UTIL_H
#include <stdio.h>
#include <stdlib.h>

extern int t_checks, t_failed;
#define CHECK(cond) do { t_checks++; if (!(cond)) { t_failed++; fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECKF(cond, ...) do { t_checks++; if (!(cond)) { t_failed++; fprintf(stderr, "%s:%d: CHECK failed: %s: ", __FILE__, __LINE__, #cond); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
#define RUN(fn) do { int before = t_failed; fn(); printf("%-36s %s\n", #fn, t_failed == before ? "ok" : "FAILED"); } while (0)
#endif
