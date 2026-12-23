#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <sys/mman.h>
#include <unistd.h>
extern uint64_t hot(unsigned char *, void *, uint16_t, bool);
int main(void) {
  long n = sysconf(_SC_PAGESIZE);
  unsigned char *p = mmap(0, 2*n, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
  assert(p != MAP_FAILED && !mprotect(p+n, n, PROT_NONE));
  uint16_t masks[] = {65535, 0, 0xabcd, 0xff};
  for (int i = 2; i < 10; ++i)
    for (unsigned v = 0; v < 65536; ++v) {
      p[n-i] = v >> 8;
      p[n-i+1] = v;
      for (unsigned j = 0; j < 4; ++j)
        assert(hot(p+n-i, p, masks[j], false) == (uintptr_t)p+(v&masks[j]));
    }
}
