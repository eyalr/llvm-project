#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

uint64_t probe_count(const unsigned char *, size_t, unsigned char *);

enum { INPUT_PAGE = 4096, PREFIX_LENGTH = 64 };
static _Alignas(INPUT_PAGE) unsigned char prefix[INPUT_PAGE];
static volatile uint64_t sink;

static uint64_t timestamp(clockid_t clock) {
  struct timespec now;
  if (clock_gettime(clock, &now))
    exit(EXIT_FAILURE);
  return (uint64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

static uint64_t count_many(uint64_t calls, size_t length) {
  uint64_t score = 0;
  for (uint64_t i = 0; i < calls; ++i)
    score += probe_count(prefix, length, NULL);
  sink = score;
  return score;
}

int main(int argc, char **argv) {
  if (argc != 2)
    return EXIT_FAILURE;
  // Back all workers' input with the same file page at the same address.
  int input = open(argv[1], O_RDONLY);
  if (input < 0)
    return EXIT_FAILURE;
  struct stat info;
  if (fstat(input, &info) || info.st_size < PREFIX_LENGTH ||
      sysconf(_SC_PAGESIZE) != INPUT_PAGE)
    return EXIT_FAILURE;
  void *mapped = mmap(prefix, INPUT_PAGE, PROT_READ, MAP_PRIVATE | MAP_FIXED, input, 0);
  if (close(input) || mapped != prefix)
    return EXIT_FAILURE;

  uint64_t expected[PREFIX_LENGTH + 1] = {0};
  for (size_t i = 0; i < PREFIX_LENGTH; ++i) {
    unsigned b = prefix[i];
    expected[i + 1] = expected[i] +
        ((b >= '0' && b <= '9') || (b >= 'A' && b <= 'Z') ||
         (b >= 'a' && b <= 'z'));
  }
  for (size_t i = 0; i <= PREFIX_LENGTH; ++i) {
    if (probe_count(prefix, i, NULL) != expected[i]) {
      fprintf(stderr, "Oracle mismatch at length %zu\n", i);
      return EXIT_FAILURE;
    }
  }

  puts("ready");
  fflush(stdout);
  size_t length;
  uint64_t calls;
  int fields;
  while ((fields = scanf("%zu %" SCNu64, &length, &calls)) == 2) {
    if (length > PREFIX_LENGTH || !calls)
      return EXIT_FAILURE;
    count_many(calls / 8, length);
    uint64_t wall = timestamp(CLOCK_MONOTONIC);
    uint64_t cpu = timestamp(CLOCK_PROCESS_CPUTIME_ID);
    uint64_t score = count_many(calls, length);
    cpu = timestamp(CLOCK_PROCESS_CPUTIME_ID) - cpu;
    wall = timestamp(CLOCK_MONOTONIC) - wall;
    if (score != calls * expected[length]) {
      fprintf(stderr, "Timed count mismatch at length %zu\n", length);
      return EXIT_FAILURE;
    }
    printf("%" PRIu64 "\t%" PRIu64 "\n", cpu, wall);
    fflush(stdout);
  }
  return fields == EOF ? EXIT_SUCCESS : EXIT_FAILURE;
}
