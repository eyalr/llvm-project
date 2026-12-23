#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef unsigned char B;
extern size_t dynamic(const B *, size_t, B);
extern size_t guaranteed(const B *, size_t, B);
extern size_t bounded(const B *, size_t, B);
extern size_t medium(const B *, size_t, B);
extern size_t nonmatch(const B *, size_t, B);
static _Alignas(64) B buf[65536 + 64];
int main(void) {
  size_t checked = 0;
  for (int mode = 0; mode < 4; mode++) {
    for (size_t j = 0; j < sizeof buf; j++)
      buf[j] = mode == 0 ? 0 : mode == 1 ? 255 : mode == 2 ? j : rand() % 5;
    for (int k = 0; k < 64; k++) {
      B x = mode == 1 ? 255 : mode == 2 ? 42 : 0;
      size_t sum = 0, counts[2048];
      const B *p = buf + k;
      for (size_t n = 0; n <= 65536; n++) {
        if (n)
          sum += p[n - 1] == x;
        if (n < 2048)
          counts[n] = sum;
        if (n > 160 && (n < 480 || n > 544) && (n < 1984 || n > 2112) &&
            n % 8128 > 96 && n % 8128 < 8064 && n != 65536)
          continue;
        assert(dynamic(p, n, x) == sum);
        assert(nonmatch(p, n, x) == n - sum);
        assert(bounded(p, n, x) == counts[n & 511]);
        assert(medium(p, n, x) == counts[n & 2047]);
        if (k % 32 == 0)
          assert(guaranteed(p, n, x) == sum);
        ++checked;
      }
    }
  }
  printf("%zu cases passed\n", checked);
}
