#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
typedef size_t Fn(const unsigned char *, size_t, unsigned char);
extern Fn base_stdcount, single_stdcount, small_stdcount;
static volatile size_t sink;
static long tick(void) {
  struct timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return t.tv_sec * 1000000000L + t.tv_nsec;
}
#define MAX (32u << 20)
static _Alignas(64) unsigned char buf[MAX + 64];
int main(void) {
  Fn *fn[] = {base_stdcount, single_stdcount, small_stdcount};
  for (unsigned i = 0; i < sizeof buf; i++)
    buf[i] = (i * 2654435769u) >> 24;
  for (unsigned n = 4096; n <= MAX; n *= 2)
    for (int r = -3; r < 31; r++) {
      int start = rand() % 3, d = 1 + rand() % 2;
      unsigned offset = rand() % 64;
      unsigned loops = (1 << 21) / n + 1;
      double t[3];
      size_t m[3] = {};
      for (int a = 0; a < 3; a++) {
        int v = (start + d * a) % 3;
        long b = tick();
        size_t z = 0;
        for (unsigned i = 0; i < loops; i++)
          z += fn[v](buf + offset, n, 10);
        t[v] = (tick() - b) / (double)loops;
        sink = m[v] = z;
      }
      if (m[0] != m[1] || m[0] != m[2])
        abort();
      if (r >= 0)
        printf("%u %d %.4f %.4f %.4f\n", n, offset, t[0], t[1], t[2]);
    }
}
