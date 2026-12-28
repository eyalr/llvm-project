#define _GNU_SOURCE
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

typedef size_t (*Scan)(const unsigned char *, size_t);
typedef size_t (*FixedScan)(const unsigned char *);

#define DECLARE(name)                                                          \
  size_t scalar_unknown_##name(const unsigned char *, size_t);                 \
  size_t opt_unknown_##name(const unsigned char *, size_t);                    \
  size_t scalar_unknown_hinted_##name(const unsigned char *, size_t);          \
  size_t opt_unknown_hinted_##name(const unsigned char *, size_t);             \
  size_t scalar_unprofiled_##name(const unsigned char *, size_t);              \
  size_t opt_unprofiled_##name(const unsigned char *, size_t);                 \
  size_t scalar_bounded_##name(const unsigned char *, size_t);                 \
  size_t opt_bounded_##name(const unsigned char *, size_t);                    \
  size_t scalar_fixed_##name(const unsigned char *);                           \
  size_t opt_fixed_##name(const unsigned char *);

DECLARE(json)
DECLARE(nonzero_json)
DECLARE(jsonb)
DECLARE(space)
DECLARE(ident)
DECLARE(alpha)

size_t opt_jsonb_or(const unsigned char *, size_t);

struct pattern {
  const char *name;
  bool (*match)(unsigned char);
  Scan scalar_unknown, opt_unknown;
  Scan scalar_unknown_hinted, opt_unknown_hinted;
  Scan scalar_unprofiled, opt_unprofiled;
  Scan scalar_bounded, opt_bounded;
  FixedScan scalar_fixed, opt_fixed;
  Scan opt_ir;
};

static bool json(unsigned char c) { return c < 32 || c == '"' || c == '\\'; }

static bool nonzero_json(unsigned char c) { return c != 0 && json(c); }

static bool jsonb(unsigned char c) { return c != '\'' && json(c); }

static bool space(unsigned char c) {
  return c != ' ' && c != '\t' && c != '\n' && c != '\r';
}

static bool alpha(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool ident(unsigned char c) {
  return !alpha(c) && !(c >= '0' && c <= '9') && c != '_';
}

#define PATTERN(name, fixture)                                                 \
  {#name,                                                                      \
   name,                                                                       \
   scalar_unknown_##name,                                                      \
   opt_unknown_##name,                                                         \
   scalar_unknown_hinted_##name,                                               \
   opt_unknown_hinted_##name,                                                  \
   scalar_unprofiled_##name,                                                   \
   opt_unprofiled_##name,                                                      \
   scalar_bounded_##name,                                                      \
   opt_bounded_##name,                                                         \
   scalar_fixed_##name,                                                        \
   opt_fixed_##name,                                                           \
   fixture}

static const struct pattern patterns[] = {
    PATTERN(json, NULL),          PATTERN(nonzero_json, NULL),
    PATTERN(jsonb, opt_jsonb_or), PATTERN(space, NULL),
    PATTERN(ident, NULL),         PATTERN(alpha, NULL),
};

static size_t oracle(const struct pattern *pattern, const unsigned char *input,
                     size_t bound) {
  for (size_t i = 0; i < bound; ++i)
    if (pattern->match(input[i]))
      return i;
  return bound;
}

static void check(const struct pattern *pattern, const char *scenario, size_t n,
                  size_t expect, size_t scalar, size_t optimized) {
  if (expect == scalar && expect == optimized)
    return;
  fprintf(stderr,
          "%s %s at bound %zu: expected %zu, scalar %zu, optimized %zu\n",
          pattern->name, scenario, n, expect, scalar, optimized);
  exit(1);
}

static unsigned char *guarded_page(size_t size) {
  unsigned char *region =
      mmap(NULL, size * 3, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (region == MAP_FAILED ||
      mprotect(region + size, size, PROT_READ | PROT_WRITE) != 0) {
    perror("guarded page");
    exit(2);
  }
  return region + size;
}

static uint32_t rng = 0xb137892d;

static unsigned char random_byte(void) {
  rng ^= rng << 13;
  rng ^= rng >> 17;
  rng ^= rng << 5;
  return (unsigned char)rng;
}

int main(void) {
  long page = sysconf(_SC_PAGESIZE);
  if (page < 1024) {
    fprintf(stderr, "Unexpected page size %ld\n", page);
    return 2;
  }
  unsigned char *readable = guarded_page((size_t)page);
  unsigned char *end = readable + page;
  const unsigned boundary_hits[] = {0, 1, 7, 15, 16, 31, 32, 63, 64, 127, 128};
  size_t comparisons = 0;

  for (size_t p = 0; p < sizeof(patterns) / sizeof(patterns[0]); ++p) {
    const struct pattern *pattern = &patterns[p];
    unsigned char hit = 0, miss = 0;
    for (unsigned c = 0; c < 256; ++c) {
      if (pattern->match((unsigned char)c))
        hit = (unsigned char)c;
      else
        miss = (unsigned char)c;
    }
    check(pattern, "null empty", 0, 0, pattern->scalar_unknown(NULL, 0),
          pattern->opt_unknown(NULL, 0));
    comparisons++;

    for (size_t align = 0; align < 64; ++align) {
      unsigned char *input = end - 256 - align;
      for (unsigned value = 0; value < 256; ++value) {
        memset(input, miss, 256);
        input[96 + (value & 63)] = (unsigned char)value;
        input[255] = hit;
        size_t expected = oracle(pattern, input, 256);
        check(pattern, "every byte and alignment", 256, expected,
              pattern->scalar_fixed(input), pattern->opt_fixed(input));
        comparisons++;
      }
    }

    unsigned char *bounded = end - 256;
    for (size_t n = 0; n <= 256; ++n) {
      for (size_t first = 0; first <= n; ++first) {
        memset(bounded, miss, 256);
        if (n < 256)
          bounded[n] = hit;
        if (first < n) {
          bounded[first] = hit;
          bounded[n - 1] = hit;
        }
        check(pattern, "first hit and masked tail", n, first,
              pattern->scalar_bounded(bounded, n),
              pattern->opt_bounded(bounded, n));
        check(pattern, "unprofiled first hit and tail", n, first,
              pattern->scalar_unprofiled(bounded, n),
              pattern->opt_unprofiled(bounded, n));
        if (pattern->opt_ir) {
          check(pattern, "profiled table predicate with exception", n, first,
                pattern->scalar_bounded(bounded, n),
                pattern->opt_ir(bounded, n));
          comparisons++;
        }
        comparisons++;
        comparisons++;
      }
    }
    if (!pattern->match(0)) {
      for (size_t n = 1; n <= 256; ++n) {
        memset(bounded, 0, 256);
        bounded[n - 1] = hit;
        check(pattern, "predicated-out zero bytes", n, n - 1,
              pattern->scalar_bounded(bounded, n),
              pattern->opt_bounded(bounded, n));
        comparisons++;
      }
    }
    for (size_t repeat = 0; repeat < 256; ++repeat) {
      for (size_t i = 0; i < 256; ++i)
        bounded[i] = random_byte();
      size_t expected = oracle(pattern, bounded, 256);
      check(pattern, "clamped large bound", SIZE_MAX, expected,
            pattern->scalar_bounded(bounded, SIZE_MAX),
            pattern->opt_bounded(bounded, SIZE_MAX));
      comparisons++;
    }

    for (size_t length = 1; length <= 512; ++length) {
      unsigned char *input = end - length;
      memset(input, miss, length);
      check(pattern, "no hit at guard", length, length,
            pattern->scalar_unknown(input, length),
            pattern->opt_unknown(input, length));
      comparisons++;
      input[length - 1] = hit;
      const size_t counts[] = {length, length + 1, length + 256, SIZE_MAX};
      for (size_t b = 0; b < sizeof(counts) / sizeof(counts[0]); ++b) {
        const size_t n = counts[b];
        check(pattern, "last readable byte", n, length - 1,
              pattern->scalar_unknown(input, n),
              pattern->opt_unknown(input, n));
        check(pattern, "hinted last readable byte", n, length - 1,
              pattern->scalar_unknown_hinted(input, n),
              pattern->opt_unknown_hinted(input, n));
        comparisons++;
        comparisons++;
        for (size_t k = 0; k < sizeof(boundary_hits) / sizeof(boundary_hits[0]);
             ++k) {
          size_t i = boundary_hits[k];
          if (i >= length - 1)
            break;
          input[i] = hit;
          check(pattern, "bounded read with early stop before guard", n, i,
                pattern->scalar_unknown(input, n),
                pattern->opt_unknown(input, n));
          check(pattern, "hinted early stop before guard", n, i,
                pattern->scalar_unknown_hinted(input, n),
                pattern->opt_unknown_hinted(input, n));
          comparisons++;
          input[i] = miss;
          comparisons++;
        }
      }
    }
  }

  printf("Passed %zu early-exit comparisons across %zu byte classes\n",
         comparisons, sizeof(patterns) / sizeof(patterns[0]));
  return 0;
}
