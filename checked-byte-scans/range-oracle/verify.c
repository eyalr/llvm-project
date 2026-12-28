#define _GNU_SOURCE

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

struct kernel {
  const char *name;
  uint64_t (*count)(const uint8_t *, uint64_t, uint64_t);
  uint8_t mask;
  int negate;
  uint8_t table[256];
};

#include "cases.inc"

static const size_t lengths[] = {
    0, 1, 2, 3, 4, 5, 7, 8, 9, 11, 12, 13, 14, 15, 16, 17,
    19, 20, 21, 23, 24, 25, 27, 28, 29, 30, 31, 32, 33, 47, 48, 49, 63, 64, 65};
static const uint64_t seeds[] = {0, 3, UINT64_C(0xFFFFFFFE),
                                 UINT64_C(0x100000000), UINT64_MAX - 32,
                                 UINT64_MAX - 1, UINT64_MAX};

static uint64_t comparisons, wraps, wraps_at_least_16_bytes;

static void check(const struct kernel *kernel, const uint8_t *input,
                  size_t length) {
  uint64_t total = 0;
  for (size_t i = 0; i < length; ++i) {
    int selected = (kernel->table[input[i]] & kernel->mask) != 0;
    total += (selected != kernel->negate);
  }
  for (size_t i = 0; i < sizeof(seeds) / sizeof(*seeds); ++i) {
    uint64_t expected = seeds[i] + total;
    uint64_t actual = kernel->count(input, length, seeds[i]);
    if (actual != expected) {
      fprintf(stderr, "%s length=%zu seed=%" PRIu64
                      " expected=%" PRIu64 " actual=%" PRIu64 "\n",
              kernel->name, length, seeds[i], expected, actual);
      exit(EXIT_FAILURE);
    }
    ++comparisons;
    if (expected < seeds[i]) {
      ++wraps;
      wraps_at_least_16_bytes += length >= 16;
    }
  }
}

int main(void) {
  long page_size = sysconf(_SC_PAGESIZE);
  if (page_size < 256)
    return EXIT_FAILURE;
  uint8_t *guard = mmap(NULL, 3 * (size_t)page_size, PROT_NONE,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (guard == MAP_FAILED)
    return EXIT_FAILURE;
  uint8_t *page = guard + page_size;
  if (mprotect(page, page_size, PROT_READ | PROT_WRITE))
    return EXIT_FAILURE;

  for (size_t k = 0; k < sizeof(kernels) / sizeof(*kernels); ++k) {
    for (size_t i = 0; i < sizeof(lengths) / sizeof(*lengths); ++i) {
      size_t length = lengths[i];
      uint8_t *end = page + page_size - length;
      for (unsigned byte = 0; byte < 256; ++byte) {
        // A uniform window tests each byte independently. Windows at the
        // second boundary place every byte in every lane using an odd stride.
        if (length)
          memset(page, byte, length);
        check(&kernels[k], page, length);
        for (size_t j = 0; j < length; ++j)
          end[j] = (uint8_t)(byte + j * 53);
        check(&kernels[k], end, length);
      }
    }
  }
  if (munmap(guard, 3 * (size_t)page_size))
    return EXIT_FAILURE;
  printf("{\"comparisons\": %" PRIu64 ", \"wraps\": %" PRIu64
         ", \"wraps_at_least_16_bytes\": %" PRIu64 "}\n",
         comparisons, wraps, wraps_at_least_16_bytes);
  return EXIT_SUCCESS;
}
