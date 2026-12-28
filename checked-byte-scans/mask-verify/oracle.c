#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint64_t (*probe)(const uint8_t *);
volatile uint64_t observed;

#define DECLARE(W, R)                                      \
  extern uint64_t mask_##W##_##R##_0(const uint8_t *);      \
  extern uint64_t mask_##W##_##R##_1(const uint8_t *);
#define DECLARE_WIDTH(W) DECLARE(W, 8) DECLARE(W, 16) DECLARE(W, 32) DECLARE(W, 64)
DECLARE_WIDTH(8)
DECLARE_WIDTH(16)
DECLARE_WIDTH(32)
DECLARE_WIDTH(64)

#define ROW(W, R) { mask_##W##_##R##_0, mask_##W##_##R##_1 }
#define WIDTH(W) {ROW(W, 8), ROW(W, 16), ROW(W, 32), ROW(W, 64)}
static const probe probes[4][4][2] = {
  WIDTH(8), WIDTH(16), WIDTH(32), WIDTH(64)
};
static const unsigned widths[] = {8, 16, 32, 64};

static void check(unsigned width_index, uint64_t mask) {
  unsigned width = widths[width_index];
  unsigned first = 0;
  uint8_t bytes[8];
  while (first < width && !(mask & (UINT64_C(1) << first)))
    ++first;
  for (unsigned i = 0; i < sizeof(bytes); ++i)
    bytes[i] = (uint8_t)(mask >> (8 * i));
  for (unsigned result_index = 0; result_index < 4; ++result_index) {
    for (unsigned guarded = 0; guarded < 2; ++guarded) {
      uint64_t expected = guarded && mask == 0 ? UINT64_MAX : first;
      observed = ~mask;
      uint64_t actual = probes[width_index][result_index][guarded](bytes);
      if (actual != expected || (!guarded && observed != mask)) {
        fprintf(stderr,
                "i%u → i%u guarded=%u mask=%016" PRIx64
                " expected=%" PRIu64 " actual=%" PRIu64 " observed=%016" PRIx64 "\n",
                width, widths[result_index], guarded, mask, expected, actual,
                observed);
        exit(EXIT_FAILURE);
      }
    }
  }
}

int main(void) {
  uint64_t state = UINT64_C(0x7583a9a8730149bd);
  for (unsigned k = 0; k < 4; ++k) {
    unsigned width = widths[k];
    uint64_t limit = UINT64_MAX >> (64 - width);
    unsigned samples = 0;
    if (width <= 16) {
      for (uint64_t mask = 0; mask <= limit; ++mask, ++samples)
        check(k, mask);
    } else {
      check(k, 0);
      check(k, limit);
      samples += 2;
      for (unsigned bit = 0; bit < width; ++bit) {
        uint64_t one = UINT64_C(1) << bit;
        check(k, one);
        check(k, limit ^ one);
        check(k, one - 1);
        check(k, limit & ~(one - 1));
        samples += 4;
      }
      for (unsigned i = 0; i < 50000; ++i, ++samples) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        check(k, state & limit);
      }
    }
    printf("i%u masks=%u calls=%u\n", width, samples, samples * 8);
  }
}
