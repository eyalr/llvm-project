#include <assert.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>
typedef unsigned Decoder(const unsigned char *, unsigned);
extern Decoder big_add, big_or, big_xor, little_add, little_xor;
int main(void) {
  long n = sysconf(_SC_PAGESIZE);
  unsigned char *p = mmap(0, 2*n, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
  assert(p != MAP_FAILED && !mprotect(p+n, n, PROT_NONE));
  const unsigned masks[] = {~0u, 0, 0xabcd, 0xff};
  for (int i = 2; i < 10; ++i)
    for (unsigned v = 0; v < 65536; ++v) {
      unsigned char *q = p+n-i;
      q[0] = v >> 8;
      q[1] = v;
      unsigned le = (v >> 8) | ((v & 255) << 8);
      for (unsigned j = 0; j < 4; ++j) {
        unsigned m = masks[j];
        assert(big_add(q,m) == (v&m));
        assert(big_or(q,m) == (v&m));
        assert(big_xor(q,m) == (v&m));
        assert(little_add(q,m) == (le&m));
        assert(little_xor(q,m) == (le&m));
      }
    }
}
