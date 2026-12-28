#include <stddef.h>

#define CONCAT_IMPL(a, b) a##b
#define CONCAT(a, b) CONCAT_IMPL(a, b)
#define FN(kind, name) CONCAT(CONCAT(PREFIX, kind), name)

static const unsigned char json_stop[256] = {
    [0 ... 31] = 1,
    ['"'] = 1,
    ['\\'] = 1,
};
static const unsigned char json_ok[256] = {
    [32 ... 33] = 1,
    [35 ... 38] = 1,
    [40 ... 91] = 1,
    [93 ... 255] = 1,
};
static const unsigned char json_space[256] = {
    [' '] = 1,
    ['\t'] = 1,
    ['\n'] = 1,
    ['\r'] = 1,
};
static const unsigned char identifier[256] = {
    ['0' ... '9'] = 1,
    ['A' ... 'Z'] = 1,
    ['_'] = 1,
    ['a' ... 'z'] = 1,
};
static const unsigned char flags[256] = {
    [' '] = 2,
    ['0' ... '9'] = 4,
    ['A' ... 'Z'] = 8,
    ['a' ... 'z'] = 9,
};

#define SCAN(test)                                                             \
  for (size_t i = 0; i < n; ++i)                                               \
    if (test)                                                                  \
      return i;                                                                \
  return n

#define CASE(name, test)                                                       \
  __attribute__((noinline)) size_t FN(unknown_, name)(const unsigned char *s,  \
                                                      size_t n) {              \
    SCAN(test);                                                                \
  }                                                                            \
  __attribute__((noinline)) size_t FN(unknown_hinted_, name)(                  \
      const unsigned char *s, size_t n) {                                      \
    SCAN(__builtin_expect(!!(test), 0));                                       \
  }                                                                            \
  __attribute__((noinline)) size_t FN(unprofiled_, name)(                      \
      const unsigned char s[static 256], size_t n) {                           \
    n = n < 256 ? n : 256;                                                     \
    SCAN(test);                                                                \
  }                                                                            \
  __attribute__((noinline)) size_t FN(bounded_, name)(                         \
      const unsigned char s[static 256], size_t n) {                           \
    n = n < 256 ? n : 256;                                                     \
    SCAN(__builtin_expect(!!(test), 0));                                       \
  }                                                                            \
  __attribute__((noinline)) size_t FN(fixed_, name)(                           \
      const unsigned char s[static 256]) {                                     \
    const size_t n = 256;                                                      \
    SCAN(__builtin_expect(!!(test), 0));                                       \
  }

CASE(json, json_stop[s[i]])
CASE(nonzero_json, s[i] != 0 && json_stop[s[i]])
CASE(jsonb, !((json_ok[s[i]] != 0) | (s[i] == '\'')))
CASE(space, !json_space[s[i]])
CASE(ident, !identifier[s[i]])
CASE(alpha, flags[s[i]] & 8)
