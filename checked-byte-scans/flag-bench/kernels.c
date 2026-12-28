#include <stddef.h>
#include <stdint.h>

#include "git-sane-ctype.h"

// Prefix each object independently so every variant can share one harness.
#define CONCAT2(a, b) a##b
#define CONCAT(a, b) CONCAT2(a, b)
#define FN(name) CONCAT(VARIANT, name)
#define sane_ctype FN(_table)
#include "git-ctype.c"

uint64_t FN(_alnum)(const unsigned char *restrict src, size_t n,
                    unsigned char *restrict dst) {
  for (size_t i = 0; i < n; ++i)
    dst[i] = isalnum(src[i]);
  return 0;
}

uint64_t FN(_nonalnum)(const unsigned char *restrict src, size_t n,
                       unsigned char *restrict dst) {
  for (size_t i = 0; i < n; ++i)
    dst[i] = !isalnum(src[i]);
  return 0;
}

uint64_t FN(_count)(const unsigned char *restrict src, size_t n,
                    unsigned char *restrict dst) {
  uint64_t count = 0;
  (void)dst;
  for (size_t i = 0; i < n; ++i)
    count += isalnum(src[i]);
  return count;
}

uint64_t FN(_filter)(const unsigned char *restrict src, size_t n,
                     unsigned char *restrict dst) {
  for (size_t i = 0; i < n; ++i)
    dst[i] = !isalnum(src[i]) ? '.' : src[i];
  return 0;
}

uint64_t FN(_digit)(const unsigned char *restrict src, size_t n,
                    unsigned char *restrict dst) {
  for (size_t i = 0; i < n; ++i)
    dst[i] = isdigit(src[i]);
  return 0;
}

uint64_t FN(_blame)(const unsigned char *restrict src, size_t n,
                    unsigned char *restrict dst) {
  unsigned score = 1;
  const char *cp = (const char *)src;
  const char *ep = cp + n;
  (void)dst;
#include "blame-loop.inc"
  return score;
}
