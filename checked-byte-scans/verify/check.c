#define _GNU_SOURCE
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

typedef size_t (*Count)(const unsigned char *, size_t);
typedef void (*Map)(const unsigned char *, unsigned char *, size_t);

#define TABLE(name, mask, ...)                                                 \
  size_t scalar_count_##name(const unsigned char *, size_t);                   \
  size_t vector_count_##name(const unsigned char *, size_t);                   \
  void scalar_map_##name(const unsigned char *, unsigned char *, size_t);      \
  void vector_map_##name(const unsigned char *, unsigned char *, size_t);      \
  size_t scalar_locate_##name(const unsigned char *, size_t);                  \
  size_t vector_locate_##name(const unsigned char *, size_t);
#include "cases.inc"
#undef TABLE

struct case_desc {
  const char *name;
  unsigned char mask;
  unsigned char table[256];
  Count scalar_count, vector_count;
  Map scalar_map, vector_map;
  Count scalar_locate, vector_locate;
};

#define TABLE(name, mask, ...)                                                 \
  {#name,                                                                      \
   mask,                                                                       \
   {__VA_ARGS__},                                                              \
   scalar_count_##name,                                                        \
   vector_count_##name,                                                        \
   scalar_map_##name,                                                          \
   vector_map_##name,                                                          \
   scalar_locate_##name,                                                       \
   vector_locate_##name},
static const struct case_desc cases[] = {
#include "cases.inc"
};
#undef TABLE

static uint32_t rng_state = 0x27b9fc61;

static uint32_t random_word(void) {
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 17;
  rng_state ^= rng_state << 5;
  return rng_state;
}

static unsigned char *one_page(size_t page_size) {
  unsigned char *pages =
      mmap(NULL, page_size * 3, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (pages == MAP_FAILED ||
      mprotect(pages + page_size, page_size, PROT_READ | PROT_WRITE) != 0) {
    perror("guarded allocation");
    exit(2);
  }
  return pages + page_size;
}

static void fail(const struct case_desc *test, const char *operation,
                 const char *scenario, size_t length, size_t expected,
                 size_t actual) {
  fprintf(stderr, "%s: %s %s at length %zu, expected %zu, got %zu\n",
          test->name, scenario, operation, length, expected, actual);
  exit(1);
}

static void check(const struct case_desc *test, const char *scenario,
                  const unsigned char *input, unsigned char *expected,
                  unsigned char *output, size_t length) {
  size_t want = 0;
  size_t wanted_index = length;
  for (size_t i = 0; i < length; i++) {
    const unsigned char value = test->table[input[i]] & test->mask;
    want += value;
    if (wanted_index == length && value == 0)
      wanted_index = i;
  }
  size_t scalar = test->scalar_count(input, length);
  size_t actual = test->vector_count(input, length);
  if (want != scalar)
    fail(test, "reference count", scenario, length, want, scalar);
  if (want != actual)
    fail(test, "count", scenario, length, want, actual);
  scalar = test->scalar_locate(input, length);
  actual = test->vector_locate(input, length);
  if (wanted_index != scalar)
    fail(test, "reference locate", scenario, length, wanted_index, scalar);
  if (wanted_index != actual)
    fail(test, "locate", scenario, length, wanted_index, actual);

  test->scalar_map(input, expected, length);
  test->vector_map(input, output, length);
  for (size_t i = 0; i < length; i++) {
    const unsigned char value = test->table[input[i]] & test->mask;
    if (expected[i] != value)
      fail(test, "reference map", scenario, length, value, expected[i]);
    if (expected[i] != output[i])
      fail(test, "map", scenario, length, expected[i], output[i]);
  }
}

static void check_alias(const struct case_desc *test, size_t length,
                        int offset) {
  unsigned char expected[1032], actual[1032];
  for (size_t i = 0; i < sizeof(expected); i++)
    expected[i] = actual[i] = random_word();
  test->scalar_map(expected + 3, expected + 3 + offset, length);
  test->vector_map(actual + 3, actual + 3 + offset, length);
  for (size_t i = 0; i < sizeof(expected); i++)
    if (expected[i] != actual[i])
      fail(test, "map", "overlap", length, expected[i], actual[i]);
}

int main(void) {
  const long system_page_size = sysconf(_SC_PAGESIZE);
  if (system_page_size < 1024) {
    fprintf(stderr, "Unexpected page size %ld\n", system_page_size);
    return 2;
  }
  const size_t page_size = (size_t)system_page_size;
  unsigned char *const input = one_page(page_size);
  unsigned char *const expected = one_page(page_size);
  unsigned char *const output = one_page(page_size);
  unsigned long calls = 0;

  for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
    const struct case_desc *test = &cases[c];
    for (size_t align = 0; align < 64; align++) {
      for (unsigned value = 0; value < 256; value++)
        input[align + value] = (unsigned char)value;
      check(test, "all byte values", input + align, expected + align,
            output + align, 256);
      calls++;
    }
    check(test, "empty", NULL, NULL, NULL, 0);
    calls++;
    for (size_t length = 0; length <= 1024; length++) {
      unsigned char *const tail = input + page_size - length;
      for (size_t i = 0; i < length; i++)
        tail[i] = (unsigned char)random_word();
      check(test, "input/output end guard", tail, expected + page_size - length,
            output + page_size - length, length);
      check(test, "input/output start guard", input, expected, output, length);
      calls += 2;
      for (int offset = -3; offset <= 3; offset += 3)
        check_alias(test, length, offset);
      calls += 3;
    }
    int hit = -1, miss = -1;
    for (unsigned value = 0; value < 256; value++) {
      if (test->table[value] & test->mask)
        hit = value;
      else
        miss = value;
    }
    if (hit >= 0 && miss >= 0) {
      for (size_t first_miss = 0; first_miss < 256; first_miss++) {
        unsigned char *const tail = input + page_size - first_miss - 1;
        memset(tail, hit, first_miss);
        tail[first_miss] = (unsigned char)miss;
        size_t actual = test->vector_locate(tail, first_miss + 1024);
        if (first_miss != actual)
          fail(test, "locate", "early stop at end guard", first_miss + 1024,
               first_miss, actual);
        calls++;
      }
    }
  }
  printf("Passed %lu case/pattern combinations across %zu classes\n", calls,
         sizeof(cases) / sizeof(cases[0]));
}
