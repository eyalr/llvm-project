#define _GNU_SOURCE
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

typedef uint64_t (*Kernel)(const unsigned char *, size_t, unsigned char *);
typedef struct {
  const char *name;
  Kernel count;
  Kernel blame;
} Variant;
typedef struct {
  size_t offset;
  size_t length;
} Record;

#define DECLARE(name)                                                          \
  uint64_t name##_count(const unsigned char *, size_t, unsigned char *);         \
  uint64_t name##_blame(const unsigned char *, size_t, unsigned char *);
#define ROW(name) {#name, name##_count, name##_blame},
#include "variants.h"
VARIANTS(DECLARE)
static const Variant variants[] = {VARIANTS(ROW)};
enum { NV = sizeof(variants) / sizeof(variants[0]) };

static volatile uint64_t sink;
static uint64_t verified;

static void fail(const char *where) {
  perror(where);
  exit(EXIT_FAILURE);
}

static size_t ascii_count(const unsigned char *src, size_t n) {
  size_t count = 0;
  for (size_t i = 0; i < n; ++i) {
    unsigned c = src[i];
    count += (c >= 48 && c <= 57) || (c >= 65 && c <= 90) ||
             (c >= 97 && c <= 122);
  }
  return count;
}

static void check(const unsigned char *src, size_t n) {
  uint64_t count = ascii_count(src, n);
  for (size_t i = 0; i < NV; ++i) {
    const Variant *v = &variants[i];
    // Both source kernels deliberately ignore dst.
    if (v->count(src, n, NULL) != count || v->blame(src, n, NULL) != count + 1) {
      fprintf(stderr, "Oracle mismatch: %s on %zu bytes\n", v->name, n);
      exit(EXIT_FAILURE);
    }
    verified += 2;
  }
}

static void boundaries(void) {
  long result = sysconf(_SC_PAGESIZE);
  if (result < 2048)
    fail("page size");
  size_t page = (size_t)result;
  unsigned char *guard = mmap(NULL, 3 * page, PROT_NONE,
                              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (guard == MAP_FAILED || mprotect(guard + page, page, PROT_READ | PROT_WRITE))
    fail("guarded page");
  unsigned char *src = guard + page;
  for (size_t i = 0; i < page; ++i)
    src[i] = (unsigned char)(i * 149 + (i >> 8));
  for (size_t n = 0; n <= 289; ++n) {
    check(src, n);
    check(src + page - n, n);
  }
  for (size_t n = 1023; n <= 1025; ++n)
    check(src + page - n, n);
  for (size_t offset = 0; offset < 64; ++offset)
    for (size_t n = 0; n <= 65; ++n)
      check(src + offset, n);
  for (unsigned byte = 0; byte < 256; ++byte) {
    src[page - 1] = (unsigned char)byte;
    check(src + page - 1, 1);
  }
  if (munmap(guard, 3 * page))
    fail("munmap");
}

static uint64_t cpu_ns(void) {
  struct timespec t;
  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t))
    fail("clock_gettime");
  return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static uint64_t measure(Kernel run, const unsigned char *src,
                        const Record *records, size_t count, uint64_t repeats) {
  uint64_t value = 0;
  uint64_t start = cpu_ns();
  for (uint64_t i = 0; i < repeats; ++i)
    for (size_t j = 0; j < count; ++j)
      value += run(src + records[j].offset, records[j].length, NULL);
  uint64_t elapsed = cpu_ns() - start;
  sink ^= value;
  return elapsed;
}

static void paired(const unsigned char *src, const Record *records, size_t count,
                   size_t bytes, const char *dataset, int blame, unsigned trials,
                   uint64_t period, uint64_t calls) {
  uint64_t reps = 1;
  if (calls)
    reps = calls / count + (calls % count != 0);
  else
    while (measure(blame ? variants[0].blame : variants[0].count, src,
                   records, count, reps) < period)
      reps *= 2;
  for (unsigned v = 0; v < NV; ++v)
    measure(blame ? variants[v].blame : variants[v].count, src, records, count, reps);
  for (unsigned trial = 0; trial < trials; ++trial) {
    for (unsigned slot = 0; slot < NV; ++slot) {
      unsigned v = (slot + trial) % NV;
      if ((trial / NV) % 2)
        v = NV - 1 - v;
      uint64_t elapsed = measure(blame ? variants[v].blame : variants[v].count,
                                 src, records, count, reps);
      printf("%s\t%zu\t%s\t%u\t%s\t%" PRIu64 "\t%" PRIu64 "\t%zu\n",
             dataset, bytes, blame ? "blame" : "count", trial,
             variants[v].name, reps, elapsed, count);
    }
  }
}

static void blame_lines(const unsigned char *src, size_t n, const char *dataset,
                        unsigned trials, uint64_t period, uint64_t calls) {
  size_t count = src[n - 1] != '\n';
  for (size_t i = 0; i < n; ++i)
    count += src[i] == '\n';
  Record *lines = calloc(count, sizeof(*lines));
  if (!lines)
    fail("line records");
  size_t start = 0;
  size_t next = 0;
  for (size_t i = 0; i < n; ++i) {
    if (src[i] != '\n' && i + 1 != n)
      continue;
    size_t length = i + 1 - start;
    check(src + start, length);
    lines[next++] = (Record){start, length};
    start += length;
  }
  if (next != count)
    abort();
  if (trials) {
    char label[1024];
    snprintf(label, sizeof(label), "%s:lines", dataset);
    paired(src, lines, count, n, label, 1, trials, period, 0);
    size_t tiny_count = 0, tiny_bytes = 0;
    for (size_t i = 0; i < count; ++i) {
      if (lines[i].length > 8)
        continue;
      lines[tiny_count++] = lines[i];
      tiny_bytes += lines[i].length;
    }
    snprintf(label, sizeof(label), "%s:tiny_lines", dataset);
    if (tiny_count)
      paired(src, lines, tiny_count, tiny_bytes, label, 1, trials, period, calls);
  }
  free(lines);
}

static unsigned long peak_rss_kib(void) {
  FILE *status = fopen("/proc/self/status", "r");
  if (!status)
    fail("/proc/self/status");
  char line[256];
  unsigned long peak = 0;
  while (fgets(line, sizeof(line), status))
    if (sscanf(line, "VmHWM: %lu kB", &peak) == 1)
      break;
  if (fclose(status) || !peak)
    fail("VmHWM");
  return peak;
}

int main(int argc, char **argv) {
  if (argc < 5)
    return EXIT_FAILURE;
  unsigned trials = (unsigned)strtoul(argv[1], NULL, 10);
  uint64_t period = strtoull(argv[2], NULL, 10) * 1000000;
  uint64_t short_calls = strtoull(argv[3], NULL, 10);
  boundaries();
  puts("dataset\tbytes\tkernel\ttrial\tvariant\trepeats\tcpu_ns\trecords");
  for (int i = 4; i < argc; ++i) {
    FILE *file = fopen(argv[i], "rb");
    if (!file || fseek(file, 0, SEEK_END))
      fail(argv[i]);
    long length = ftell(file);
    if (length < 65 || fseek(file, 0, SEEK_SET))
      fail(argv[i]);
    size_t n = (size_t)length;
    unsigned char *src = malloc(n);
    if (!src || fread(src, 1, n, file) != n || fclose(file))
      fail(argv[i]);
    const char *slash = strrchr(argv[i], '/');
    const char *dataset = slash ? slash + 1 : argv[i];
    check(src, n);
#ifdef COUNT_ONLY
    blame_lines(src, n, dataset, 0, period, short_calls);
#else
    blame_lines(src, n, dataset, trials, period, short_calls);
#endif
    if (trials) {
      Record whole = {0, n};
      paired(src, &whole, 1, n, dataset, 0, trials, period, 0);
      if (i == 4) {
        static const size_t lengths[] = {
            2, 4, 7, 8, 9, 15, 16, 17,
#ifdef COUNT_ONLY
            23,
#endif
            31, 32, 33, 63, 64, 65,
        };
        for (size_t j = 0; j < sizeof(lengths) / sizeof(lengths[0]); ++j) {
          Record prefix = {0, lengths[j]};
          check(src, prefix.length);
          paired(src, &prefix, 1, prefix.length, dataset, 0, trials, period, short_calls);
#ifndef COUNT_ONLY
          if (prefix.length <= 16)
            paired(src, &prefix, 1, prefix.length, dataset, 1, trials, period, short_calls);
#endif
        }
      }
    }
    free(src);
  }
  fprintf(stderr, "oracle_calls=%" PRIu64 "\npeak_rss_kib=%lu\n", verified, peak_rss_kib());
  return EXIT_SUCCESS;
}
