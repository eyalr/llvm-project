#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#ifdef CHECK_COUNT
#define PROBE probe_count
#define INITIAL_SCORE 0
#define MAX_CHECK_LENGTH 64
#else
#define PROBE probe_blame
#define INITIAL_SCORE 1
#define MAX_CHECK_LENGTH 7
#endif
uint64_t PROBE(const unsigned char *, size_t, unsigned char *);

static _Alignas(64) unsigned char prefix[64];
static volatile uint64_t sink;

static uint64_t cpu_ns(void) {
  struct timespec now;
  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &now))
    exit(EXIT_FAILURE);
  return (uint64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

static uint64_t measure(uint64_t calls, size_t length) {
  uint64_t score = 0;
  uint64_t start = cpu_ns();
  for (uint64_t i = 0; i < calls; ++i)
    score += PROBE(prefix, length, NULL);
  uint64_t elapsed = cpu_ns() - start;
  sink = score;
  return elapsed;
}

int main(int argc, char **argv) {
  if (argc != 3 && argc != 4)
    return EXIT_FAILURE;
  FILE *file = fopen(argv[1], "rb");
  if (!file || fread(prefix, 1, sizeof(prefix), file) != sizeof(prefix) || fclose(file))
    return EXIT_FAILURE;
  uint64_t calls = strtoull(argv[2], NULL, 10);
  size_t length = argc == 4 ? strtoul(argv[3], NULL, 10) : 4;
  if (!calls || length > MAX_CHECK_LENGTH)
    return EXIT_FAILURE;
  uint64_t expected = INITIAL_SCORE;
  for (size_t n = 0; n <= MAX_CHECK_LENGTH; ++n) {
    if (PROBE(prefix, n, NULL) != expected)
      return EXIT_FAILURE;
    if (n == MAX_CHECK_LENGTH)
      break;
    unsigned b = prefix[n];
    expected += (b >= 48 && b <= 57) || (b >= 65 && b <= 90) || (b >= 97 && b <= 122);
  }
  measure(calls / 8, length);
  printf("%" PRIu64 "\n", measure(calls, length));
  return EXIT_SUCCESS;
}
