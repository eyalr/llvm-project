#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
typedef size_t Fn(const unsigned char *, size_t, unsigned char);
extern Fn base_stdcount;
extern Fn *const variants[];
static volatile size_t sink;
static long tick(void) {
  struct timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return t.tv_sec * 1000000000L + t.tv_nsec;
}
static _Alignas(64) unsigned char buf[16384 + 64];
int main(void) {
  for (int i = 0; i < sizeof buf; i++)
    buf[i] = rand();
  for (int r = -3; r < 51; r++) {
    int a = rand() % 16, d = 2 * (rand() % 8) + 1;
    for (int j = 0; j < 16; j++) {
      int v = (a + j * d) & 15;
      Fn *fn[] = {base_stdcount, variants[v], variants[v + 16],
                  variants[v + 32]};
      size_t m[4] = {};
      double t[4];
      int x = rand() % 4, step = 1 + 2 * (rand() % 2);
      for (int i = 0; i < 4; i++) {
        int k = (x + i * step) % 4;
        long b = tick();
        size_t z = 0;
        for (int h = 0; h < 256; h++)
          z += fn[k](buf + (h & 63), 16384, 10);
        t[k] = (tick() - b) / 256.;
        sink = m[k] = z;
      }
      if (m[0] != m[1] || m[0] != m[2] || m[0] != m[3])
        abort();
      if (r >= 0)
        printf("%d %.4f %.4f %.4f %.4f\n", v * 16, t[0], t[1], t[2], t[3]);
    }
  }
}
