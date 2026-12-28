#include <stddef.h>
#include <stdio.h>
#include <string.h>

static unsigned char *next_output;

unsigned char *get_buffer(size_t length) {
  (void)length;
  return next_output;
}

extern unsigned char *classify_call_buffer(const unsigned char *input,
                                           size_t length);

static unsigned char whitespace(unsigned char c) {
  return (c >= 9 && c <= 13) || c == 32;
}

static int test(size_t length, int offset) {
  unsigned char actual[2114], expected[2114];
  for (size_t i = 0; i < sizeof(actual); i++)
    actual[i] = expected[i] = (unsigned char)((i * 74 + length) % 41);
  unsigned char *expected_dst = expected + 32 + offset;
  const unsigned char *expected_src = expected + 32;
  for (size_t i = 0; i < length; i++)
    expected_dst[i] = whitespace(expected_src[i]);

  next_output = actual + 32 + offset;
  if (classify_call_buffer(actual + 32, length) != next_output ||
      memcmp(actual, expected, sizeof(actual)) != 0) {
    fprintf(stderr, "call-buffer mismatch at length %zu, offset %d\n", length,
            offset);
    return 1;
  }
  return 0;
}

int main(void) {
  unsigned checks = 0;
  for (size_t length = 0; length <= 1024; length++) {
    for (int offset = -31; offset <= 31; offset++) {
      if (test(length, offset))
        return 1;
      checks++;
    }
    if (test(length, 1024))
      return 1;
    checks++;
  }
  printf("Passed %u call-buffer overlap/disjoint cases\n", checks);
  return 0;
}
