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

#define DECLARE_KERNEL(variant, name)                                           \
  uint64_t variant##_##name(const unsigned char *, size_t, unsigned char *);
#define DECLARE_VARIANT(variant)                                                \
  DECLARE_KERNEL(variant, alnum) DECLARE_KERNEL(variant, nonalnum)                \
  DECLARE_KERNEL(variant, count) DECLARE_KERNEL(variant, filter)                 \
  DECLARE_KERNEL(variant, digit) DECLARE_KERNEL(variant, blame)
#include "variants.h"
VARIANTS(DECLARE_VARIANT)

#define KERNEL_ROW(variant)                                                     \
  {#variant, {variant##_alnum, variant##_nonalnum, variant##_count,                \
              variant##_filter, variant##_digit, variant##_blame}},
enum { ALNUM, NONALNUM, COUNT, FILTER, DIGIT, BLAME, NK };
static const struct {
  const char *name;
  Kernel kernels[NK];
} variants[] = {VARIANTS(KERNEL_ROW)};
static const char *const kernels[NK] = {
    "alnum", "nonalnum", "count", "filter", "digit", "blame"};
enum { NV = sizeof(variants) / sizeof(variants[0]) };
static volatile uint64_t sink;
static uint64_t verified;
static uint64_t target_calls;

static void fail(const char *where) {
  perror(where);
  exit(EXIT_FAILURE);
}

static int ascii_digit(unsigned c) { return c >= 48 && c <= 57; }

static int ascii_alnum(unsigned c) {
  return ascii_digit(c) || (c >= 65 && c <= 90) || (c >= 97 && c <= 122);
}

static void check(unsigned v, unsigned k, const unsigned char *src,
                  unsigned char *dst, size_t n, const char *context) {
  memset(dst, 0xa5, n);
  uint64_t actual = variants[v].kernels[k](src, n, dst);
  uint64_t expected = k == BLAME;
  for (size_t i = 0; i < n; ++i) {
    unsigned byte = src[i];
    unsigned alnum = ascii_alnum(byte);
    unsigned out = 0xa5;
    switch (k) {
    case ALNUM: out = alnum; break;
    case NONALNUM: out = !alnum; break;
    case COUNT:
    case BLAME: expected += alnum; break;
    case FILTER: out = alnum ? byte : '.'; break;
    case DIGIT: out = ascii_digit(byte); break;
    default: abort();
    }
    if (dst[i] != out) {
      fprintf(stderr, "%s %s %s n=%zu index=%zu input=%u expected=%u actual=%u\n",
              context, variants[v].name, kernels[k], n, i, byte, out, dst[i]);
      exit(EXIT_FAILURE);
    }
  }
  if (actual != expected) {
    fprintf(stderr, "%s %s %s n=%zu expected=%" PRIu64 " actual=%" PRIu64 "\n",
            context, variants[v].name, kernels[k], n, expected, actual);
    exit(EXIT_FAILURE);
  }
  ++verified;
}

static void check_all(const unsigned char *src, unsigned char *dst, size_t n,
                      const char *context) {
  for (unsigned v = 0; v < NV; ++v)
    for (unsigned k = 0; k < NK; ++k)
      check(v, k, src, dst, n, context);
}

static unsigned char *guarded(size_t page) {
  unsigned char *ptr = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE,
                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (ptr == MAP_FAILED || mprotect(ptr + page, page, PROT_NONE))
    fail("guarded page");
  return ptr;
}

static void boundaries(void) {
  long page_size = sysconf(_SC_PAGESIZE);
  if (page_size < 1025)
    fail("page size");
  size_t page = (size_t)page_size;
  unsigned char *src = guarded(page);
  unsigned char *dst = guarded(page);
  for (size_t i = 0; i < page; ++i)
    src[i] = (unsigned char)(i * 149 + (i >> 8));
  for (size_t n = 0; n <= 289; ++n)
    check_all(src + page - n, dst + page - n, n, "guard-page");
  for (size_t n = 1023; n <= 1025; ++n)
    check_all(src + page - n, dst + page - n, n, "guard-page");
  for (size_t offset = 0; offset < 64; ++offset)
    check_all(src + offset, dst + 63 - offset, 256, "alignment");
  for (unsigned byte = 0; byte < 256; ++byte) {
    src[page - 1] = (unsigned char)byte;
    check_all(src + page - 1, dst + page - 1, 1, "each-byte");
  }
  if (munmap(src, 2 * page) || munmap(dst, 2 * page))
    fail("munmap");
}

static uint64_t ns(void) {
  struct timespec t;
  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t))
    fail("clock_gettime");
  return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

typedef struct {
  size_t offset;
  size_t length;
} Record;

static uint64_t measure(Kernel run, const unsigned char *src, unsigned char *dst,
                        const Record *records, size_t count, uint64_t repeats) {
  uint64_t value = 0;
  uint64_t start = ns();
  for (uint64_t i = 0; i < repeats; ++i)
    for (size_t j = 0; j < count; ++j)
      value += run(src + records[j].offset, records[j].length, dst);
  uint64_t elapsed = ns() - start;
  sink ^= value ^ dst[0];
  return elapsed;
}

static void paired(const unsigned char *src, unsigned char *dst,
                   const Record *records, size_t count, size_t bytes,
                   const char *dataset, unsigned k, unsigned trials,
                   uint64_t period) {
  uint64_t reps = 1;
  if (target_calls) {
    reps = target_calls / count + (target_calls % count != 0);
  } else {
    while (measure(variants[0].kernels[k], src, dst, records, count, reps) <
           period / 4)
      reps *= 2;
  }
  for (unsigned v = 0; v < NV; ++v)
    measure(variants[v].kernels[k], src, dst, records, count, reps);
  for (unsigned trial = 0; trial < trials; ++trial) {
    unsigned rotation = trial % NV;
    for (unsigned slot = 0; slot < NV; ++slot) {
      unsigned rotated = (slot + rotation) % NV;
      unsigned v = (trial / NV) % 2 ? NV - 1 - rotated : rotated;
      uint64_t elapsed =
          measure(variants[v].kernels[k], src, dst, records, count, reps);
      printf("%s\t%zu\t%s\t%u\t%s\t%" PRIu64 "\t%" PRIu64 "\t%zu\n",
             dataset, bytes, kernels[k], trial, variants[v].name, reps, elapsed,
             count);
    }
  }
}

static void single_record(const unsigned char *src, unsigned char *dst,
                          size_t n, const char *dataset, unsigned trials,
                          uint64_t period, unsigned selected) {
  Record whole = {0, n};
  for (unsigned k = 0; k < NK; ++k)
    if (selected & (1u << k))
      paired(src, dst, &whole, 1, n, dataset, k, trials, period);
}

static void blame_records(const unsigned char *src, unsigned char *dst,
                          size_t n, const char *dataset, unsigned trials,
                          uint64_t period, int tiny_only) {
  size_t count = src[n - 1] != '\n';
  for (size_t i = 0; i < n; ++i)
    count += src[i] == '\n';
  Record *records = calloc(count, sizeof(*records));
  if (!records)
    fail("line records");
  size_t start = 0;
  size_t lines = 0;
  for (size_t i = 0; i < n; ++i) {
    if (src[i] != '\n' && i + 1 < n)
      continue;
    size_t length = i + 1 - start;
    for (unsigned v = 0; v < NV; ++v)
      check(v, BLAME, src + start, dst, length, dataset);
    records[lines++] = (Record){start, length};
    start += length;
  }
  if (count != lines)
    abort();

  char label[1024];
  snprintf(label, sizeof(label), "%s:lines", dataset);
  if (trials && !tiny_only)
    paired(src, dst, records, count, n, label, BLAME, trials, period);
  size_t tiny_count = 0, tiny_bytes = 0;
  for (size_t i = 0; i < count; ++i) {
    if (records[i].length > 8)
      continue;
    records[tiny_count++] = records[i];
    tiny_bytes += records[i].length;
  }
  snprintf(label, sizeof(label), "%s:tiny_lines", dataset);
  if (trials && tiny_count)
    paired(src, dst, records, tiny_count, tiny_bytes, label, BLAME, trials,
           period);
  free(records);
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
  if (argc < 6)
    return EXIT_FAILURE;
  unsigned trials = (unsigned)strtoul(argv[1], NULL, 10);
  uint64_t period = strtoull(argv[2], NULL, 10) * 1000000;
  unsigned selected = (unsigned)strtoul(argv[3], NULL, 10);
  int prefixes = atoi(argv[4]);
  target_calls = strtoull(argv[5], NULL, 10);
  if (trials && !period)
    return EXIT_FAILURE;
  boundaries();
  puts("dataset\tbytes\tkernel\ttrial\tvariant\trepeats\tcpu_ns\trecords");
  for (int i = 6; i < argc; ++i) {
    FILE *file = fopen(argv[i], "rb");
    if (!file || fseek(file, 0, SEEK_END))
      fail(argv[i]);
    long length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET))
      fail(argv[i]);
    size_t n = (size_t)length;
    unsigned char *src = malloc(n);
    unsigned char *dst = malloc(n);
    if (!src || !dst || fread(src, 1, n, file) != n || fclose(file))
      fail(argv[i]);
    const char *slash = strrchr(argv[i], '/');
    const char *dataset = slash ? slash + 1 : argv[i];
    check_all(src, dst, n, dataset);
    if (target_calls) {
      if (i == 6) {
        if (n < 8)
          return EXIT_FAILURE;
        single_record(src, dst, 4, dataset, trials, period, 1u << BLAME);
        single_record(src, dst, 8, dataset, trials, period, 1u << BLAME);
      } else {
        blame_records(src, dst, n, dataset, trials, period, 1);
      }
    } else {
      blame_records(src, dst, n, dataset,
                    selected & (1u << BLAME) ? trials : 0, period, 0);
    }
    if (trials && !target_calls) {
      single_record(src, dst, n, dataset, trials, period, selected);
      // Use the first corpus for short timings and every corpus for correctness.
      if (prefixes && i == 6 && n >= 65) {
        static const size_t short_counts[] = {2, 4, 15, 16, 17, 31, 32, 33, 65};
        for (unsigned j = 0; j < sizeof(short_counts) / sizeof(short_counts[0]); ++j)
          single_record(src, dst, short_counts[j], dataset, trials, period,
                        selected);
      }
    }
    free(src);
    free(dst);
  }
  fprintf(stderr, "oracle_calls=%" PRIu64 "\npeak_rss_kib=%lu\n", verified,
          peak_rss_kib());
  return EXIT_SUCCESS;
}
