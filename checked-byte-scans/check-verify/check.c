#define _GNU_SOURCE
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define DECLARE(PREFIX)                                                        \
  uint64_t PREFIX##specialized_stack_copy(const unsigned char *, uint32_t);    \
  uint64_t PREFIX##scan_bounded(const unsigned char *, uint64_t);              \
  uint64_t PREFIX##scan_unbounded(const unsigned char *, uint64_t);            \
  uint64_t PREFIX##poison_after_hit(uint64_t, uint64_t)
DECLARE();
DECLARE(scalar_);

static size_t checks;

static void verify(const char *name, uint64_t n, uint64_t hit,
                   uint64_t expected, uint64_t actual, uint64_t scalar) {
  ++checks;
  if (actual == expected && scalar == expected)
    return;
  fprintf(stderr,
          "%s n=%" PRIu64 " hit=%" PRIu64 " expected=%" PRIu64
          " optimized=%" PRIu64 " scalar=%" PRIu64 "\n",
          name, n, hit, expected, actual, scalar);
  exit(1);
}

static uint64_t reference(const unsigned char *bytes, uint64_t n) {
  for (uint64_t i = 0; i < n; ++i)
    if (bytes[i] == 0)
      return i;
  return n;
}

static void check_copy(unsigned char *bytes, uint32_t n, uint64_t hit) {
  uint64_t expected = n > 4096 ? UINT64_MAX : reference(bytes, n);
  verify("specialized memcpy", n, hit, expected,
         specialized_stack_copy(bytes, n),
         scalar_specialized_stack_copy(bytes, n));
}

static void check_bounded(unsigned char *bytes, uint64_t n, uint64_t hit) {
  uint64_t expected = reference(bytes, n > 256 ? 256 : n);
  verify("bounded scan", n, hit, expected, scan_bounded(bytes, n),
         scalar_scan_bounded(bytes, n));
}

static void check_unbounded(unsigned char *bytes, uint64_t n, uint64_t hit) {
  uint64_t expected = reference(bytes, n);
  verify("unknown readable extent", n, hit, expected, scan_unbounded(bytes, n),
         scalar_scan_unbounded(bytes, n));
}

int main(void) {
  long page_size = sysconf(_SC_PAGESIZE);
  if (page_size < 4096) {
    fputs("The test requires pages of at least 4096 bytes.\n", stderr);
    return 2;
  }
  unsigned char *mapping = mmap(NULL, 3 * (size_t)page_size, PROT_NONE,
                                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (mapping == MAP_FAILED) {
    perror("mmap");
    return 2;
  }
  unsigned char *page = mapping + page_size;
  unsigned char *end = page + page_size;
  if (mprotect(page, page_size, PROT_READ | PROT_WRITE) != 0) {
    perror("mprotect");
    return 2;
  }

  check_copy(end, 0, 0);
  check_copy(end, 4097, 0);
  check_copy(end, UINT32_MAX, 0);
  for (uint32_t n = 1; n <= 4096; ++n) {
    unsigned char *bytes = end - n;
    memset(bytes, 'x', n);
    check_copy(bytes, n, n);
    bytes[n - 1] = 0;
    check_copy(bytes, n, n - 1);
    bytes[0] = 0;
    check_copy(bytes, n, 0);
  }

  unsigned char *bounded = end - 256;
  memset(bounded, 'x', 256);
  for (uint64_t hit = 0; hit <= 256; ++hit) {
    if (hit < 256)
      bounded[hit] = 0;
    for (uint64_t n = 0; n <= 256; ++n)
      check_bounded(bounded, n, hit);
    check_bounded(bounded, UINT64_MAX, hit);
    if (hit < 256)
      bounded[hit] = 'x';
  }

  check_unbounded(end, 0, 0);
  check_unbounded(NULL, 0, 0);
  for (uint64_t readable = 1; readable <= 128; ++readable) {
    unsigned char *bytes = end - readable;
    memset(bytes, 'x', readable);
    bytes[readable - 1] = 0;
    check_unbounded(bytes, UINT64_MAX, readable - 1);
    bytes[0] = 0;
    check_unbounded(bytes, UINT64_MAX, 0);
  }

  for (uint64_t n = 1; n < 256; ++n) {
    const uint64_t positions[] = {0, n / 2, n - 1};
    for (size_t p = 0; p < sizeof(positions) / sizeof(positions[0]); ++p) {
      uint64_t hit = positions[p];
      verify("poison after hit", n, hit, hit, poison_after_hit(n, hit),
             scalar_poison_after_hit(n, hit));
    }
  }
  if (munmap(mapping, 3 * (size_t)page_size) != 0) {
    perror("munmap");
    return 2;
  }
  printf("PASS %zu first-byte and merged-bounds comparisons\n", checks);
  return 0;
}
