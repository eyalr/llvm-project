#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

enum { Capacity = 4096 };

extern int git_blank_bounded(const char text[static Capacity], unsigned length);
extern int jsonb_text_bounded(const unsigned char text[static Capacity], unsigned length);

static uint32_t random_state = 0xa3814d0du;

static uint32_t next_random(void) {
  random_state ^= random_state << 13;
  random_state ^= random_state >> 17;
  random_state ^= random_state << 5;
  return random_state;
}

static int accepts(unsigned char byte, int json) {
  if (json)
    return byte >= 32 && byte != '"' && byte != '\\';
  return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
}

static int scalar(const unsigned char *text, unsigned length, int json) {
  if (length > Capacity)
    return -1;
  for (unsigned i = 0; i < length; ++i)
    if (!accepts(text[i], json))
      return json ? (int)i + 1 : 0;
  return json ? 0 : 1;
}

static unsigned check_count[2];

static void check(const unsigned char *text, unsigned length, int json) {
  int expected = scalar(text, length, json);
  int actual = json ? jsonb_text_bounded(text, length)
                    : git_blank_bounded((const char *)text, length);
  if (actual != expected) {
    fprintf(stderr, "%s, case %u, n=%u, state=%08x: got %d, expected %d\n",
            json ? "JSONB" : "Git", check_count[json], length, random_state,
            actual, expected);
    exit(EXIT_FAILURE);
  }
  ++check_count[json];
}

static void check_all_lengths(unsigned char *text, int json) {
  for (unsigned length = 0; length <= Capacity; ++length) {
    memset(text, 0, Capacity); // Stop markers in every inactive byte.
    memset(text, ' ', length);
    check(text, length, json);
    if (!length)
      continue;
    unsigned positions[] = {0, length - 1, next_random() % length};
    for (unsigned i = 0; i < sizeof(positions) / sizeof(*positions); ++i) {
      text[positions[i]] = '"';
      check(text, length, json);
      text[positions[i]] = ' ';
    }
  }
  check(text, Capacity + 1, json);
}

static void check_all_byte_values(unsigned char *text, int json) {
  const unsigned lengths[] = {1, 7, 15, 16, 31, 32, 33, 63, 64, 65, 4095, 4096};
  for (unsigned i = 0; i < sizeof(lengths) / sizeof(*lengths); ++i) {
    unsigned length = lengths[i];
    for (unsigned byte = 0; byte <= UINT8_MAX; ++byte) {
      memset(text, ' ', Capacity);
      unsigned positions[] = {0, length - 1, next_random() % length};
      for (unsigned k = 0; k < sizeof(positions) / sizeof(*positions); ++k) {
        text[positions[k]] = byte;
        check(text, length, json);
        text[positions[k]] = ' ';
      }
      if (length < Capacity) {
        text[length] = byte;
        check(text, length, json);
      }
    }
  }
}

static void check_random(unsigned char *text, int json) {
  for (unsigned trial = 0; trial < 4096; ++trial) {
    unsigned length = next_random() % (Capacity + 1);
    for (unsigned i = 0; i < Capacity; ++i)
      text[i] = (unsigned char)next_random();
    // Vary first hits across the full scan instead of mostly around byte 0.
    if (trial % 2 && length)
      memset(text, ' ', next_random() % length);
    check(text, length, json);
  }
}

int main(void) {
  long page = sysconf(_SC_PAGE_SIZE);
  if (page < Capacity)
    return EXIT_FAILURE;
  unsigned char *mapping = mmap(NULL, 3 * page, PROT_NONE,
                                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (mapping == MAP_FAILED) {
    perror("mmap");
    return EXIT_FAILURE;
  }
  if (mprotect(mapping + page, page, PROT_READ | PROT_WRITE)) {
    perror("mprotect");
    return EXIT_FAILURE;
  }
  unsigned char *text = mapping + 2 * page - Capacity;
  for (int json = 0; json <= 1; ++json) {
    check_all_lengths(text, json);
    check_all_byte_values(text, json);
    check_random(text, json);
  }
  printf("Git %u and JSONB %u guarded differential cases passed\n",
         check_count[0], check_count[1]);
  return munmap(mapping, 3 * page) != 0;
}
