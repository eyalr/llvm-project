// Reuse the count variants, scalar ASCII oracle, paired timer and RSS reader.
#define main __attribute__((internal_linkage, unused)) eight_bench_main
#include "../eight-bench/driver.c"
#undef main

static void count_lines(const unsigned char *src, size_t bytes, const char *name,
                        unsigned trials, uint64_t period, uint64_t calls) {
  size_t line_count = src[bytes - 1] != '\n';
  for (size_t i = 0; i < bytes; ++i)
    line_count += src[i] == '\n';

  Record *lines = calloc(line_count, sizeof(*lines));
  Record *subset = calloc(line_count, sizeof(*subset));
  if (!lines || !subset)
    fail("line records");

  size_t start = 0, next = 0;
  for (size_t end = 0; end < bytes; ++end) {
    if (src[end] != '\n' && end + 1 < bytes)
      continue;
    size_t length = end + 1 - start;
    uint64_t expected = ascii_count(src + start, length);
    for (unsigned v = 0; v < NV; ++v) {
      uint64_t actual = variants[v].count(src + start, length, NULL);
      if (actual != expected) {
        fprintf(stderr, "%s: %s line %zu expected %" PRIu64
                        ", got %" PRIu64 "\n",
                name, variants[v].name, next + 1, expected, actual);
        exit(EXIT_FAILURE);
      }
      ++verified;
    }
    lines[next++] = (Record){start, length};
    start = end + 1;
  }
  if (next != line_count)
    abort();

  if (trials) {
    char label[1024];
    snprintf(label, sizeof(label), "%s:all", name);
    paired(src, lines, line_count, bytes, label, 0, trials, period, calls);
    for (int short_lines = 1; short_lines >= 0; --short_lines) {
      size_t count = 0, total_bytes = 0;
      for (size_t i = 0; i < line_count; ++i) {
        if ((lines[i].length <= 15) == short_lines) {
          subset[count++] = lines[i];
          total_bytes += lines[i].length;
        }
      }
      snprintf(label, sizeof(label), "%s:%s", name,
               short_lines ? "1-15" : "16-plus");
      if (count)
        paired(src, subset, count, total_bytes, label, 0, trials, period, calls);
    }
  }
  free(subset);
  free(lines);
}

int main(int argc, char **argv) {
  if (argc < 5)
    return EXIT_FAILURE;
  unsigned trials = (unsigned)strtoul(argv[1], NULL, 10);
  uint64_t period = strtoull(argv[2], NULL, 10) * 1000000;
  uint64_t calls = strtoull(argv[3], NULL, 10);

  puts("dataset\tbytes\tkernel\ttrial\tvariant\trepeats\tcpu_ns\trecords");
  for (int i = 4; i < argc; ++i) {
    FILE *file = fopen(argv[i], "rb");
    if (!file || fseek(file, 0, SEEK_END))
      fail(argv[i]);
    long file_length = ftell(file);
    if (file_length <= 0 || fseek(file, 0, SEEK_SET))
      fail(argv[i]);
    size_t bytes = (size_t)file_length;
    unsigned char *src = malloc(bytes);
    if (!src || fread(src, 1, bytes, file) != bytes || fclose(file))
      fail(argv[i]);
    const char *basename = strrchr(argv[i], '/');
    count_lines(src, bytes, basename ? basename + 1 : argv[i], trials, period, calls);
    free(src);
  }

  fprintf(stderr, "oracle_calls=%" PRIu64 "\npeak_rss_kib=%lu\n", verified, peak_rss_kib());
  return EXIT_SUCCESS;
}
