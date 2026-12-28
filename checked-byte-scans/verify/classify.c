#include <stddef.h>

#ifndef PREFIX
#error Specify a prefix for the compiled implementation
#endif
#define CONCAT_1(a, b) a##b
#define CONCAT(a, b) CONCAT_1(a, b)
#define FUNC(kind, name) CONCAT(CONCAT(PREFIX, kind), name)

#define TABLE(name, mask, ...)                                                 \
  static const unsigned char name[256] = {__VA_ARGS__};                        \
                                                                               \
  __attribute__((noinline)) size_t FUNC(count_, name)(                         \
      const unsigned char *input, size_t length) {                             \
    size_t count = 0;                                                          \
    for (size_t i = 0; i < length; i++)                                        \
      count += name[input[i]] & mask;                                          \
    return count;                                                              \
  }                                                                            \
                                                                               \
  __attribute__((noinline)) void FUNC(map_, name)(                             \
      const unsigned char *input, unsigned char *output, size_t length) {      \
    for (size_t i = 0; i < length; i++)                                        \
      output[i] = name[input[i]] & mask;                                       \
  }                                                                            \
                                                                               \
  __attribute__((noinline)) size_t FUNC(locate_, name)(                        \
      const unsigned char *input, size_t length) {                             \
    size_t i = 0;                                                              \
    while (i < length && (name[input[i]] & mask))                              \
      i++;                                                                     \
    return i;                                                                  \
  }
#include "cases.inc"
