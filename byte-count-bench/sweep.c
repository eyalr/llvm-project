#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
typedef size_t Fn(const unsigned char *, size_t, unsigned char);
extern Fn base_stdcount, lanes_stdcount, aligned_stdcount, hybrid_stdcount;
static volatile size_t sink;
static long tick(void) {
  struct timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return t.tv_sec * 1000000000L + t.tv_nsec;
}
static _Alignas(64) unsigned char buf[65536 + 64];
int main(void) {
  for (int i = 0; i < sizeof buf; i++)
    buf[i] = rand();
  Fn *f[] = {base_stdcount, lanes_stdcount, aligned_stdcount, hybrid_stdcount};
  size_t lens[] = {128, 1024, 4096, 8192, 16384, 32768, 65536};
  for (int r = -1; r < 9; r++)
    for (unsigned s = 0; s < sizeof lens / sizeof *lens; s++)
      for (int j = 0; j < 64; j++) {
        int k = (j * 37 + r * 17 + 64) & 63;
        size_t n = lens[s], loops = 524288 / n;
        double t[4];
        size_t m[4] = {};
        int start = rand() % 4, d = 1 + 2 * (rand() % 2);
        for (int a = 0; a < 4; a++) {
          int v = (start + d * a) % 4;
          long b = tick();
          size_t z = 0;
          for (int i = 0; i < loops; i++)
            z += f[v](buf + k, n, 10);
          t[v] = (tick() - b) / (double)loops;
          sink = m[v] = z;
        }
        if (m[0] != m[1] || m[0] != m[2] || m[0] != m[3])
          abort();
        if (r >= 0)
          printf("%zu %d %.4f %.4f %.4f %.4f\n", n, k, t[0], t[1], t[2], t[3]);
      }
}
