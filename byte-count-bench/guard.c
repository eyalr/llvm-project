#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
extern size_t v4_stdcount(const unsigned char *, size_t, unsigned char);
int main() {
  size_t pg = sysconf(_SC_PAGESIZE), checks = 0;
  unsigned char *p =
      mmap(0, 3 * pg, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (p == MAP_FAILED || mprotect(p + pg, pg, PROT_READ | PROT_WRITE))
    return 2;
  p += pg;
  for (int mode = 0; mode < 4; mode++) {
    for (size_t i = 0; i < pg; i++)
      p[i] = mode == 0 ? 0 : mode == 1 ? 255 : mode == 2 ? i : rand();
    for (int rev = 0; rev < 2; rev++) {
      size_t freq[256] = {0};
      for (size_t i = 0; i <= pg; i++) {
        if (i)
          freq[p[rev ? pg - i : i - 1]]++;
        for (int x = 0; x < 256; x++) {
          if (v4_stdcount(p + (rev ? pg - i : 0), i, x) != freq[x]) {
            fprintf(stderr, "failed %d %d %zu %d\n", mode, rev, i, x);
            return 1;
          }
          ++checks;
        }
      }
    }
  }
  printf("%zu passed\n", checks);
}
