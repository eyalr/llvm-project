#define _GNU_SOURCE

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

uint64_t probe_count(const unsigned char *, size_t, unsigned char *);

static void check(unsigned char *data, size_t length, const char *edge) {
  uint64_t expected = 0;
  for (size_t i = 0; i < length; ++i) {
    unsigned byte = data[i];
    expected += (byte >= 48 && byte <= 57) || (byte >= 65 && byte <= 90) ||
                (byte >= 97 && byte <= 122);
  }
  uint64_t actual = probe_count(data, length, NULL);
  if (actual != expected) {
    fprintf(stderr, "%s, length %zu: got %" PRIu64 ", expected %" PRIu64 "\n",
            edge, length, actual, expected);
    exit(EXIT_FAILURE);
  }
}

int main(void) {
  const size_t max_length = 192;
  long page = sysconf(_SC_PAGESIZE);
  if (page < 4096 || page > 65536)
    return EXIT_FAILURE;
  size_t page_bytes = (size_t)page;
  unsigned char *mapping = mmap(NULL, 3 * page_bytes, PROT_NONE,
                                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (mapping == MAP_FAILED) {
    perror("mmap");
    return EXIT_FAILURE;
  }
  unsigned char *start = mapping + page_bytes;
  unsigned char *end = start + page_bytes;
  if (mprotect(start, page_bytes, PROT_READ | PROT_WRITE) != 0) {
    perror("mprotect");
    return EXIT_FAILURE;
  }

  uint64_t tiny_calls[4] = {0};
  uint64_t long_calls = 0;
  for (size_t length = 0; length <= max_length; ++length) {
    for (unsigned edge = 0; edge < 2; ++edge) {
      unsigned char *data = edge == 0 ? start : end - length;
      const char *where = edge == 0 ? "start guard" : "end guard";
      if (length <= 3) {
        uint32_t limit = UINT32_C(1) << (8 * length);
        for (uint32_t value = 0; value < limit; ++value) {
          for (size_t i = 0; i < length; ++i)
            data[i] = (unsigned char)(value >> (8 * i));
          check(data, length, where);
          ++tiny_calls[length];
        }
      } else {
        for (unsigned byte = 0; byte < 256; ++byte) {
          for (size_t i = 0; i < length; ++i)
            data[i] = (unsigned char)byte;
          check(data, length, where);
          for (size_t i = 0; i < length; ++i)
            data[i] = (unsigned char)(byte + 37 * i);
          check(data, length, where);
          long_calls += 2;
        }
      }
    }
  }
  if (munmap(mapping, 3 * page_bytes) != 0) {
    perror("munmap");
    return EXIT_FAILURE;
  }
  uint64_t total = long_calls;
  for (unsigned n = 0; n < 4; ++n)
    total += tiny_calls[n];
  printf("{\"page_bytes\":%zu,\"maximum_length\":%zu,"
         "\"zero_length_calls\":%" PRIu64 ",\"one_byte_calls\":%" PRIu64
         ",\"two_byte_calls\":%" PRIu64 ",\"three_byte_calls\":%" PRIu64
         ",\"longer_calls\":%" PRIu64 ",\"oracle_calls\":%" PRIu64 "}\n",
         page_bytes, max_length, tiny_calls[0], tiny_calls[1], tiny_calls[2],
         tiny_calls[3], long_calls, total);
  return EXIT_SUCCESS;
}
