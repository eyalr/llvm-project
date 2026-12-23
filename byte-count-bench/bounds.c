#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
extern size_t v4_stdcount(const unsigned char *, size_t, unsigned char);
int main(void) {
  size_t page = sysconf(_SC_PAGESIZE), len = page * 128, checks = 0;
  unsigned char *map =
      mmap(NULL, len + 2 * page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  assert(map != MAP_FAILED);
  unsigned char *p = map + page;
  assert(!mprotect(p, len, PROT_READ | PROT_WRITE));
  for (int mode = 0; mode < 4; ++mode) {
    for (size_t i = 0; i < len; i++)
      p[i] = mode == 0 ? 0 : mode == 1 ? 255 : mode == 2 ? i : rand();
    for (int rev = 0; rev < 2; rev++) {
      size_t count = 0;
      int key = mode == 0 ? 0 : mode == 1 ? 255 : 42;
      for (size_t n = 0; n <= len; n++) {
        if (n)
          count += p[rev ? len - n : n - 1] == key;
        if (n > 1024 && n % 8064 > 130 && n % 8064 < 7934 && n % 8128 > 130 &&
            n % 8128 < 7998 && n % 8192 > 3 && n % 8192 < 8189 &&
            n % 32768 > 3 && n % 32768 < 32765)
          continue;
        assert(v4_stdcount(p + (rev ? len - n : 0), n, key) == count);
        checks++;
      }
    }
  }
  printf("%zu chunk boundary checks passed\n", checks);
}
