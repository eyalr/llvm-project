#define _POSIX_C_SOURCE 200809L

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { max_record = 4099 };

struct sample {
    unsigned length;
    unsigned expected;
    unsigned char bytes[max_record];
};

static void fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    exit(EXIT_FAILURE);
}

static unsigned read_uint(FILE *input)
{
    unsigned char v[4];
    if (fread(v, 1, sizeof(v), input) != sizeof(v))
        fail("truncated corpus integer");
    return (unsigned)v[0] | (unsigned)v[1] << 8 | (unsigned)v[2] << 16 | (unsigned)v[3] << 24;
}

static struct sample *load_samples(const char *path, unsigned *count)
{
    FILE *input = fopen(path, "rb");
    if (!input)
        fail("cannot open corpus");
    *count = read_uint(input);
    if (*count == 0 || *count > 10000)
        fail("incorrect corpus record count");
    struct sample *samples = calloc(*count, sizeof(*samples));
    if (!samples)
        fail("cannot allocate corpus");

    for (unsigned i = 0; i < *count; ++i) {
        struct sample *s = &samples[i];
        s->length = read_uint(input);
        s->expected = read_uint(input);
        if (s->length > max_record || fread(s->bytes, 1, s->length, input) != s->length)
            fail("incorrect corpus record length");
    }
    if (fgetc(input) != EOF)
        fail("trailing bytes in corpus");
    fclose(input);
    return samples;
}

static uint64_t cpu_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0)
        fail("clock_gettime failed");
    return UINT64_C(1000000000) * (uint64_t)ts.tv_sec + (uint64_t)ts.tv_nsec;
}

static unsigned long peak_rss(void)
{
    FILE *status = fopen("/proc/self/status", "r");
    if (!status)
        fail("cannot open process status");
    char line[256];
    unsigned long kib;
    while (fgets(line, sizeof(line), status)) {
        if (sscanf(line, "VmHWM: %lu kB", &kib) == 1) {
            fclose(status);
            return kib;
        }
    }
    fail("VmHWM missing from process status");
    return 0;
}

#ifdef BENCH_SQLITE
#include "sqlite-api.h"

struct runner {
    sqlite3 *db;
    sqlite3_stmt *statement;
};

static struct runner open_runner(const char *operation)
{
    struct runner runner = {0};
    if (strcmp(operation, "sqlite") != 0)
        fail("unknown SQLite operation");
    if (sqlite3_open(":memory:", &runner.db) != SQLITE_OK ||
        sqlite3_prepare_v2(runner.db, "SELECT json_valid(?1,8)", -1, &runner.statement, NULL)
            != SQLITE_OK)
        fail(sqlite3_errmsg(runner.db));
    return runner;
}

static int invoke(const struct runner *runner, const struct sample *sample)
{
    if (sqlite3_bind_blob(runner->statement, 1, sample->bytes, (int)sample->length, SQLITE_STATIC)
            != SQLITE_OK || sqlite3_step(runner->statement) != SQLITE_ROW)
        fail(sqlite3_errmsg(runner->db));
    const int result = sqlite3_column_int(runner->statement, 0);
    if (sqlite3_reset(runner->statement) != SQLITE_OK)
        fail(sqlite3_errmsg(runner->db));
    return result;
}

static void close_runner(const struct runner *runner)
{
    sqlite3_finalize(runner->statement);
    sqlite3_close(runner->db);
}
#else
typedef int (*scan)(const char *, unsigned);
typedef int (*scan_bytes)(const unsigned char *, unsigned);

int ws_blank_line(const char *, int);
int git_blank_bounded(const char [static 4096], unsigned);
int git_blank_fixed(const char [static 4096], unsigned);
int git_blank_local(const char *, unsigned);
int jsonb_text_bounded(const unsigned char [static 4096], unsigned);
int jsonb_text_fixed(const unsigned char [static 4096], unsigned);
int jsonb_text_generic(const unsigned char *, unsigned);
int jsonb_text_local(const unsigned char *, unsigned);
int tar_null_bounded(const char [static 512], unsigned);
int tar_null_generic(const char *, unsigned);

struct runner {
    scan scan_chars;
    scan_bytes scan_bytes;
};

static int git_blank_generic(const char *text, unsigned length)
{
    return ws_blank_line(text, (int)length);
}

static struct runner open_runner(const char *operation)
{
    if (strcmp(operation, "git-bounded") == 0)
        return (struct runner){.scan_chars = git_blank_bounded};
    if (strcmp(operation, "git-fixed") == 0)
        return (struct runner){.scan_chars = git_blank_fixed};
    if (strcmp(operation, "git-generic") == 0)
        return (struct runner){.scan_chars = git_blank_generic};
    if (strcmp(operation, "git-local") == 0)
        return (struct runner){.scan_chars = git_blank_local};
    if (strcmp(operation, "json-bounded") == 0)
        return (struct runner){.scan_bytes = jsonb_text_bounded};
    if (strcmp(operation, "json-fixed") == 0)
        return (struct runner){.scan_bytes = jsonb_text_fixed};
    if (strcmp(operation, "json-generic") == 0)
        return (struct runner){.scan_bytes = jsonb_text_generic};
    if (strcmp(operation, "json-local") == 0)
        return (struct runner){.scan_bytes = jsonb_text_local};
    if (strcmp(operation, "tar-bounded") == 0)
        return (struct runner){.scan_chars = tar_null_bounded};
    if (strcmp(operation, "tar-generic") == 0)
        return (struct runner){.scan_chars = tar_null_generic};
    fail("unknown scanner operation");
    return (struct runner){0};
}

static int invoke(const struct runner *runner, const struct sample *sample)
{
    if (runner->scan_bytes)
        return runner->scan_bytes(sample->bytes, sample->length);
    return runner->scan_chars((const char *)sample->bytes, sample->length);
}

static void close_runner(const struct runner *runner)
{
    (void)runner;
}
#endif

static uint64_t mix(uint64_t digest, int result)
{
    return (digest ^ (unsigned)result) * UINT64_C(1099511628211);
}

int main(int argc, char **argv)
{
    if (argc != 4)
        fail("usage: driver <operation> <records file> <iterations>");
    char *end = NULL;
    uint64_t iterations = strtoull(argv[3], &end, 10);
    if (!*argv[3] || *end || argv[3][0] == '-')
        fail("invalid iteration count");

    unsigned count;
    struct sample *samples = load_samples(argv[2], &count);
    const struct runner runner = open_runner(argv[1]);
    uint64_t digest = UINT64_C(14695981039346656037);
    for (unsigned i = 0; i < count; ++i) {
        const int result = invoke(&runner, &samples[i]);
        if (result < 0 || (samples[i].expected != UINT32_MAX && (unsigned)result != samples[i].expected))
            fail("scanner result differs from the independent corpus oracle");
        digest = mix(digest, result);
    }

    uint64_t timed_digest = digest;
    unsigned index = 0;
    uint64_t start = cpu_ns();
    for (uint64_t i = 0; i < iterations; ++i) {
        timed_digest = mix(timed_digest, invoke(&runner, &samples[index]));
        if (++index == count)
            index = 0;
    }
    uint64_t elapsed = cpu_ns() - start;
    printf("%" PRIu64 "\t%lu\t%016" PRIx64 "\t%016" PRIx64 "\n",
           elapsed, peak_rss(), digest, timed_digest);
    close_runner(&runner);
    free(samples);
    return EXIT_SUCCESS;
}
