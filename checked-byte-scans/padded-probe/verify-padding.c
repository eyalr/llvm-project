#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

extern int git_blank_bounded(const char text[static 4096], unsigned length);
extern int jsonb_text_bounded(const unsigned char text[static 4096], unsigned length);

static void check(const unsigned char *buffer, unsigned length,
                  int git_expected, int json_expected) {
  int git = git_blank_bounded((const char *)buffer, length);
  int json = jsonb_text_bounded(buffer, length);
  if (git != git_expected || json != json_expected) {
    fprintf(stderr, "n=%u Git %d/%d JSONB %d/%d\n",
            length, git, git_expected, json, json_expected);
    exit(EXIT_FAILURE);
  }
}

int main(void) {
  long page = sysconf(_SC_PAGE_SIZE);
  if (page < 4096)
    return EXIT_FAILURE;
  unsigned char *base = mmap(NULL, 3 * page, PROT_NONE,
                             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (base == MAP_FAILED || mprotect(base + page, page, PROT_READ | PROT_WRITE))
    return EXIT_FAILURE;
  unsigned char *buffer = base + 2 * page - 4096;
  unsigned checks = 0;
  for (unsigned length = 0; length <= 4096; ++length) {
    // NUL in every padding byte is a false hit for both classifiers.
    memset(buffer, 0, 4096);
    memset(buffer, ' ', length);
    check(buffer, length, 1, 0);
    ++checks;
    if (!length)
      continue;
    const unsigned hits[] = {0, length / 2, length - 1};
    for (unsigned i = 0; i < sizeof(hits) / sizeof(*hits); ++i) {
      buffer[hits[i]] = '"';
      check(buffer, length, 0, hits[i] + 1);
      buffer[hits[i]] = ' ';
      ++checks;
    }
  }
  check(buffer, 4097, -1, -1);
  printf("%u comparisons passed per scanner\n", checks + 1);
  return munmap(base, 3 * page) != 0;
}
