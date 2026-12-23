#include <assert.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>
extern uint64_t hot(unsigned char *, void *);
int main(void) {
  long n = sysconf(_SC_PAGESIZE);
  unsigned char *p = mmap(0, 2*n, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
  assert(p != MAP_FAILED && !mprotect(p+n, n, PROT_NONE));
  for (int i = 2; i < 10; ++i)
    for (unsigned v = 0; v < 65536; ++v) {
      p[n-i] = v >> 8;
      p[n-i+1] = v;
      assert(hot(p+n-i, 0) == v);
    }
}
