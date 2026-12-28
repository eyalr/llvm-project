#define _GNU_SOURCE

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

typedef uint64_t (*count_fn)(const unsigned char *, uint64_t, uint64_t);

uint64_t count_zero(const unsigned char *, uint64_t, uint64_t);
uint64_t count_seeded(const unsigned char *, uint64_t, uint64_t);
uint64_t count_reversed(const unsigned char *, uint64_t, uint64_t);
uint64_t count_negated(const unsigned char *, uint64_t, uint64_t);
uint64_t count_custom(const unsigned char *, uint64_t, uint64_t);
uint64_t count_custom_negated(const unsigned char *, uint64_t, uint64_t);
uint64_t count_irregular(const unsigned char *, uint64_t, uint64_t);
uint64_t count_shifted(const unsigned char *, uint64_t, uint64_t);

enum classification { ALNUM, CUSTOM, IRREGULAR, CLASS_COUNT };

struct kernel {
  const char *name;
  count_fn run;
  enum classification kind;
  int negate;
  int use_seed;
};

static const struct kernel kernels[] = {
    {"count_zero", count_zero, ALNUM, 0, 0},
    {"count_seeded", count_seeded, ALNUM, 0, 1},
    {"count_reversed", count_reversed, ALNUM, 0, 1},
    {"count_negated", count_negated, ALNUM, 1, 1},
    {"count_custom", count_custom, CUSTOM, 0, 1},
    {"count_custom_negated", count_custom_negated, CUSTOM, 1, 1},
    {"count_irregular", count_irregular, IRREGULAR, 0, 1},
    {"count_shifted", count_shifted, CUSTOM, 0, 1},
};

static const uint64_t seeds[] = {
    0,
    3,
    UINT64_C(0x00000000FFFFFFFE),
    UINT64_C(0x00000000FFFFFFFF),
    UINT64_C(0x0000000100000000),
    UINT64_C(0x0000000100000001),
    UINT64_MAX - 63,
    UINT64_MAX - 15,
    UINT64_MAX - 7,
    UINT64_MAX - 1,
    UINT64_MAX,
};

static uint64_t calls;
static uint64_t inputs;
static uint64_t crossings32;
static uint64_t wraps64;
static uint64_t wide_crossings32;
static uint64_t wide_wraps64;

static void check(const unsigned char *input, size_t length, const char *where) {
  uint64_t totals[CLASS_COUNT] = {0};
  for (size_t i = 0; i < length; ++i) {
    unsigned byte = input[i];
    totals[ALNUM] += (byte >= 48 && byte <= 57) ||
                     (byte >= 65 && byte <= 90) ||
                     (byte >= 97 && byte <= 122);
    totals[CUSTOM] += (byte >= 3 && byte <= 9) ||
                      (byte >= 61 && byte <= 83) ||
                      (byte >= 199 && byte <= 224);
    totals[IRREGULAR] += (byte & 3) != 0;
  }

  ++inputs;
  for (size_t i = 0; i < sizeof(kernels) / sizeof(kernels[0]); ++i) {
    const struct kernel *kernel = &kernels[i];
    uint64_t total = totals[kernel->kind];
    if (kernel->negate)
      total = length - total;

    for (size_t s = 0; s < sizeof(seeds) / sizeof(seeds[0]); ++s) {
      uint64_t seed = seeds[s];
      uint64_t initial = kernel->use_seed ? seed : 0;
      uint64_t expected = initial + total;
      uint64_t actual = kernel->run(input, length, seed);
      if (actual != expected) {
        fprintf(stderr,
                "%s failed at %s input %" PRIu64 " length %zu seed 0x%016" PRIx64
                ": got 0x%016" PRIx64 ", expected 0x%016" PRIx64 "\n",
                kernel->name, where, inputs, length, seed, actual, expected);
        exit(EXIT_FAILURE);
      }
      ++calls;
      int crossed32 = initial <= UINT32_MAX && expected > UINT32_MAX;
      int wrapped64 = expected < initial;
      crossings32 += crossed32;
      wraps64 += wrapped64;
      if (length >= 16 && kernel->kind != IRREGULAR &&
          kernel->run != count_shifted) {
        wide_crossings32 += crossed32;
        wide_wraps64 += wrapped64;
      }
    }
  }
}

static void fill(unsigned char *buffer, size_t length, unsigned pattern) {
  uint32_t rng = UINT32_C(0x506CB9ED);
  for (size_t i = 0; i < length; ++i) {
    switch (pattern) {
    case 0:
      buffer[i] = (unsigned char)(i * 73 + 123);
      break;
    case 1:
      buffer[i] = 65;
      break;
    case 2:
      buffer[i] = 0;
      break;
    default:
      rng ^= rng << 13;
      rng ^= rng >> 17;
      rng ^= rng << 5;
      buffer[i] = (unsigned char)rng;
      break;
    }
  }
}

int main(void) {
  long page = sysconf(_SC_PAGESIZE);
  if (page < 4096 || page > 65536) {
    fprintf(stderr, "Page size outside the bounded harness range: %ld\n", page);
    return EXIT_FAILURE;
  }
  size_t size = (size_t)page;
  unsigned char *map = mmap(NULL, 3 * size, PROT_NONE,
                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (map == MAP_FAILED) {
    perror("mmap");
    return EXIT_FAILURE;
  }
  unsigned char *start = map + size;
  unsigned char *end = start + size;
  if (mprotect(start, size, PROT_READ | PROT_WRITE) != 0) {
    perror("mprotect");
    return EXIT_FAILURE;
  }

  for (unsigned pattern = 0; pattern < 4; ++pattern) {
    fill(start, size, pattern);
    for (size_t length = 0; length <= 192; ++length) {
      check(start, length, "page start");
      check(end - length, length, "page end");
      for (size_t offset = 0; offset < 32; ++offset)
        check(start + 128 + offset, length, "all alignments");
    }
    for (size_t offset = 0; offset < 32; ++offset)
      check(start + offset, size - offset, "near full page");
  }
  for (unsigned byte = 0; byte < 256; ++byte) {
    memset(end - 65, (unsigned char)byte, 65);
    check(end - 65, 65, "each possible byte");
    check(end - 4, 4, "each possible byte in one epilogue step");
    check(end - 12, 12, "each possible byte in three epilogue steps");
    check(end - 20, 20, "each possible byte in the main loop and epilogue");
  }

  if (wide_crossings32 == 0 || wide_wraps64 == 0)
    return EXIT_FAILURE;
  if (munmap(map, 3 * size) != 0) {
    perror("munmap");
    return EXIT_FAILURE;
  }

  printf("{\"page_bytes\":%zu,\"input_cases\":%" PRIu64
         ",\"oracle_calls\":%" PRIu64 ",\"crossed_32_bit_boundary\":%" PRIu64
         ",\"wrapped_64_bit_count\":%" PRIu64
         ",\"wide_inputs_crossed_32_bit_boundary\":%" PRIu64
         ",\"wide_inputs_wrapped_64_bit_count\":%" PRIu64 "}\n",
         size, inputs, calls, crossings32, wraps64, wide_crossings32, wide_wraps64);
  return EXIT_SUCCESS;
}
