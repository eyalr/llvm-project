#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
static uint64_t hist[4096][512];
void __dispatch_count(unsigned site, unsigned op) {
  if (site < 4096 && op < 512)
    ++hist[site][op];
}
__attribute__((destructor)) static void flush_counts(void) {
  const char *path = getenv("DISPATCH_OUT");
  if (!path)
    return;
  FILE *f = fopen(path, "w");
  if (!f)
    return;
  for (unsigned i = 1; i < 4096; i++)
    for (unsigned j = 0; j < 512; j++)
      if (hist[i][j])
        fprintf(f, "%u %u %llu\n", i, j, (unsigned long long)hist[i][j]);
  fclose(f);
}
