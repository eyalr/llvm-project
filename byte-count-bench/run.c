#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
typedef size_t Fn(const unsigned char *, size_t, unsigned char);
extern Fn base_stdcount, lanes_stdcount, aligned_stdcount, hybrid_stdcount;
static volatile size_t sink;
long tick(void) {
  struct timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return t.tv_sec * 1000000000L + t.tv_nsec;
}
static unsigned char buf[65536 + 65];
static int lengths[4096];
int main(void) {
  for (int i = 0; i < sizeof(buf); i++)
    buf[i] = rand();
  Fn *fn[4] = {base_stdcount, lanes_stdcount, aligned_stdcount,
               hybrid_stdcount};
  int ns[] = {0,    1,     2,     3,     4,    5,    6,    7,    8,    9,
              12,   15,    16,    24,    31,   32,   33,   48,   63,   64,
              65,   127,   128,   256,   129,  255,  257,  511,  512,  513,
              1024, 2047,  2048,  2049,  4095, 4096, 4097, 8127, 8128, 8129,
              8192, 16384, 32768, 65536, -7,   -31,  -63,  -127, -4096};
  for (int s = 0; s < sizeof(ns) / sizeof(*ns); s++) {
    int n = ns[s], loops = n < 0 ? 8192 : 262144 / (n ? n : 1) + 128;
    for (int i = 0; i < 4096; i++)
      lengths[i] = n < 0 ? 1 + rand() % (-n) : n;
    for (int r = -3; r < 51; r++) {
      int start = rand() % 4, step = 1 + 2 * (rand() % 2);
      double times[4];
      size_t results[4] = {0};
      unsigned char *p = buf + (rand() % 64);
      for (int k = 0; k < 4; k++) {
        int v = (start + k * step) % 4;
        long t = tick();
        size_t total = 0;
        if (n < 0) {
          for (int i = 0; i < loops; i++)
            total += fn[v](p, lengths[i & 4095], 10);
        } else {
          for (int i = 0; i < loops; i++)
            total += fn[v](p, n, 10);
        }
        times[v] = (tick() - t) / (double)loops;
        sink = results[v] = total;
      }
      if (results[0] != results[1] || results[0] != results[2] ||
          results[0] != results[3])
        abort();
      if (r >= 0)
        printf("%d %.5f %.5f %.5f %.5f\n", n, times[0], times[1], times[2],
               times[3]);
    }
  }
}
