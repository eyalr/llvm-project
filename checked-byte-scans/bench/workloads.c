#define _POSIX_C_SOURCE 200809L

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef BENCH_SQLITE
#include "sqlite3.h"
#elif defined(BENCH_PHP)
char *zend_str_tolower_copy(char *dest, const char *source, size_t length);
void zend_str_tolower(char *str, size_t length);
#else
#include "cJSON.h"
#endif

enum { sample_count = 64 };

struct bytes {
    char *start;
    size_t size;
};

struct sample {
    struct bytes text;
    struct bytes json;
};

static void fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    exit(EXIT_FAILURE);
}

static char *allocate(size_t size)
{
    char *result = malloc(size);
    if (!result) {
        fail("out of memory");
    }
    return result;
}

static void make_json(struct sample *sample)
{
    static const char hex[] = "0123456789abcdef";
    char *out = allocate(2 + sample->text.size * 6 + 1);
    char *next = out;

    *next++ = '"';
    for (size_t i = 0; i < sample->text.size; ++i) {
        unsigned char byte = sample->text.start[i];
        if (byte == '"' || byte == '\\') {
            *next++ = '\\';
            *next++ = (char)byte;
        } else if (byte < 0x20) {
            memcpy(next, "\\u00", 4);
            next += 4;
            *next++ = hex[byte >> 4];
            *next++ = hex[byte & 15];
        } else {
            *next++ = (char)byte;
        }
    }
    *next++ = '"';
    *next = '\0';
    sample->json = (struct bytes){out, (size_t)(next - out)};
}

static struct sample make_sample(const char *corpus, size_t index)
{
    static const char plain[] =
        "INFO request GET /api/v1/reports status=200 host=cache-07 "
        "method=GET latency_us=125 client=mobile server=west origin=internal ";
    static const char mixed[] =
        "INFO request GET /api/v1/reports status=200 \"cache hit\" "
        "region=Montréal latency_us=125\nclient=mobile\\ios exception=none ";
    static const char dense[] = "A\\z\"b\nc\td\re\001f\002g\003";
    const char *pattern;
    size_t copies, tail;

    if (strcmp(corpus, "short") == 0) {
        static const size_t lengths[] = {
            0, 1, 2, 3, 4, 7, 8, 15, 16, 17, 23, 31, 32, 33, 63, 64,
        };
        pattern = plain;
        copies = 0;
        tail = lengths[index % (sizeof(lengths) / sizeof(lengths[0]))];
    } else if (strcmp(corpus, "plain") == 0 || strcmp(corpus, "large") == 0) {
        pattern = plain;
        copies = (strcmp(corpus, "large") == 0 ? 481 : 13) + index % 47;
        tail = index % 19;
    } else if (strcmp(corpus, "mixed") == 0) {
        pattern = mixed;
        copies = 2 + index % 11;
        /* Keep every UTF-8 character intact while exercising tail sizes. */
        tail = index % 19;
    } else if (strcmp(corpus, "dense") == 0) {
        pattern = dense;
        copies = 9 + index % 11;
        tail = index % 9;
    } else if (strcmp(corpus, "all-bytes") == 0) {
        size_t length = 256 + index;
        char *text = allocate(length + 1);
        for (size_t i = 0; i < length; ++i) {
            text[i] = (char)(i + index);
        }
        text[length] = '\0';
        return (struct sample){.text = {text, length}};
    } else {
        fail("unknown corpus");
        return (struct sample){0};
    }

    size_t pattern_length = strlen(pattern);
    size_t length = copies * pattern_length + tail;
    char *text = allocate(length + 1);
    for (size_t i = 0; i < copies; ++i) {
        memcpy(text + i * pattern_length, pattern, pattern_length);
    }
    memcpy(text + copies * pattern_length, pattern, tail);
    text[length] = '\0';

    struct sample sample = {.text = {text, length}};
    make_json(&sample);
    return sample;
}

static uint64_t mix_byte(uint64_t digest, unsigned char byte)
{
    return (digest ^ byte) * UINT64_C(1099511628211);
}

static uint64_t hash_bytes(uint64_t digest, const struct bytes *bytes)
{
    for (size_t i = 0; i < bytes->size; ++i) {
        digest = mix_byte(digest, (unsigned char)bytes->start[i]);
    }
    return mix_byte(digest, 0xff);
}

static void check_result(const char *operation, const struct sample *sample,
                         const struct bytes *result)
{
    if (strcmp(operation, "parse") == 0 || strcmp(operation, "extract") == 0) {
        if (result->size != sample->text.size
            || memcmp(result->start, sample->text.start, result->size) != 0) {
            fail("parse did not recover the original input bytes");
        }
    }

    int lower = strcmp(operation, "lower") == 0
             || strcmp(operation, "lower-copy") == 0
             || strcmp(operation, "lower-in-place") == 0;
    int upper = strcmp(operation, "upper") == 0;
    if (!lower && !upper) {
        return;
    }
    if (result->size != sample->text.size) {
        fail("case conversion changed the byte length");
    }
    for (size_t i = 0; i < result->size; ++i) {
        unsigned char expected = sample->text.start[i];
        if (lower && expected >= 'A' && expected <= 'Z') {
            expected += 'a' - 'A';
        }
        if (upper && expected >= 'a' && expected <= 'z') {
            expected -= 'a' - 'A';
        }
        if ((unsigned char)result->start[i] != expected) {
            fail("case conversion did not follow SQLite ASCII semantics");
        }
    }
}

#ifdef BENCH_SQLITE
struct library {
    sqlite3 *database;
    sqlite3_stmt *statement;
    int reads_json;
    int reads_blob;
};

static struct library open_library(const char *operation)
{
    struct library lib = {0};
    if (sqlite3_open(":memory:", &lib.database) != SQLITE_OK) {
        fail("sqlite3_open failed");
    }

    const char *sql;
    if (strcmp(operation, "lower") == 0) {
        sql = "SELECT lower(?1)";
    } else if (strcmp(operation, "upper") == 0) {
        sql = "SELECT upper(?1)";
    } else if (strcmp(operation, "quote") == 0) {
        sql = "SELECT json_quote(?1)";
    } else if (strcmp(operation, "extract") == 0) {
        sql = "SELECT json_extract(?1, '$')";
        lib.reads_json = 1;
    } else if (strcmp(operation, "quote-blob") == 0) {
        sql = "SELECT quote(?1)";
        lib.reads_blob = 1;
    } else {
        fail("unknown SQLite operation");
        return lib;
    }

    if (sqlite3_prepare_v2(lib.database, sql, -1, &lib.statement, NULL) != SQLITE_OK) {
        fail(sqlite3_errmsg(lib.database));
    }
    return lib;
}

static struct bytes invoke(const struct library *lib, const struct sample *sample)
{
    const struct bytes *input = lib->reads_json ? &sample->json : &sample->text;
    int bind_status = lib->reads_blob
        ? sqlite3_bind_blob(lib->statement, 1, input->start,
                            (int)input->size, SQLITE_STATIC)
        : sqlite3_bind_text(lib->statement, 1, input->start,
                            (int)input->size, SQLITE_STATIC);
    if (bind_status != SQLITE_OK || sqlite3_step(lib->statement) != SQLITE_ROW) {
        fail(sqlite3_errmsg(lib->database));
    }
    const unsigned char *result = sqlite3_column_text(lib->statement, 0);
    if (!result) {
        fail(sqlite3_errmsg(lib->database));
    }
    return (struct bytes){(char *)result, (size_t)sqlite3_column_bytes(lib->statement, 0)};
}

static void release(const struct library *lib, struct bytes result)
{
    (void)result;
    if (sqlite3_reset(lib->statement) != SQLITE_OK) {
        fail(sqlite3_errmsg(lib->database));
    }
}

static void close_library(struct library *lib)
{
    sqlite3_finalize(lib->statement);
    sqlite3_close(lib->database);
}
#elif defined(BENCH_PHP)
enum { php_buffer_size = 100000 };

struct library {
    char *buffer;
    int in_place;
};

static struct library open_library(const char *operation)
{
    if (strcmp(operation, "lower-copy") == 0) {
        return (struct library){.buffer = allocate(php_buffer_size)};
    }
    if (strcmp(operation, "lower-in-place") == 0) {
        return (struct library){.buffer = allocate(php_buffer_size), .in_place = 1};
    }
    fail("unknown PHP operation");
    return (struct library){0};
}

static struct bytes invoke(const struct library *lib, const struct sample *sample)
{
    if (sample->text.size >= php_buffer_size) {
        fail("sample exceeds the PHP scratch buffer");
    }
    if (lib->in_place) {
        memcpy(lib->buffer, sample->text.start, sample->text.size + 1);
        zend_str_tolower(lib->buffer, sample->text.size);
    } else {
        zend_str_tolower_copy(lib->buffer, sample->text.start, sample->text.size);
    }
    return (struct bytes){lib->buffer, sample->text.size};
}

static void release(const struct library *lib, struct bytes result)
{
    (void)lib;
    (void)result;
}

static void close_library(struct library *lib)
{
    free(lib->buffer);
}
#else
struct library {
    int parse;
};

static struct library open_library(const char *operation)
{
    if (strcmp(operation, "parse") == 0) {
        return (struct library){.parse = 1};
    }
    if (strcmp(operation, "print") == 0) {
        return (struct library){.parse = 0};
    }
    fail("unknown cJSON operation");
    return (struct library){0};
}

static struct bytes invoke(const struct library *lib, const struct sample *sample)
{
    cJSON *value;
    if (lib->parse) {
        value = cJSON_ParseWithLength(sample->json.start, sample->json.size + 1);
    } else {
        value = cJSON_CreateStringReference(sample->text.start);
    }
    if (!value) {
        fail("cJSON parse or create failed");
    }

    char *result;
    if (lib->parse) {
        const char *text = cJSON_GetStringValue(value);
        result = text ? strdup(text) : NULL;
    } else {
        result = cJSON_PrintUnformatted(value);
    }
    cJSON_Delete(value);
    if (!result) {
        fail("cJSON result failed");
    }
    return (struct bytes){result, strlen(result)};
}

static void release(const struct library *lib, struct bytes result)
{
    (void)lib;
    free(result.start);
}

static void close_library(struct library *lib)
{
    (void)lib;
}
#endif

static uint64_t process_cpu_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) {
        fail("clock_gettime failed");
    }
    return UINT64_C(1000000000) * (uint64_t)ts.tv_sec + (uint64_t)ts.tv_nsec;
}

static unsigned long peak_rss_kib(void)
{
    FILE *status = fopen("/proc/self/status", "r");
    if (!status) {
        fail("cannot open process status");
    }
    char line[256];
    unsigned long kib;
    while (fgets(line, sizeof(line), status)) {
        if (sscanf(line, "VmHWM: %lu kB", &kib) == 1) {
            fclose(status);
            return kib;
        }
    }
    fclose(status);
    fail("VmHWM missing from process status");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fail("usage: bin <operation> <corpus> <iterations>");
    }
    const char *operation = argv[1], *corpus = argv[2];
    if (strcmp(corpus, "all-bytes") == 0
        && strcmp(operation, "lower") != 0 && strcmp(operation, "upper") != 0
        && strcmp(operation, "lower-copy") != 0
        && strcmp(operation, "lower-in-place") != 0) {
        fail("the all-bytes corpus only supports case conversion");
    }
    char *end = NULL;
    uint64_t iterations = strtoull(argv[3], &end, 10);
    if (!*argv[3] || *end || argv[3][0] == '-') {
        fail("invalid iteration count");
    }

    struct sample samples[sample_count];
    for (size_t i = 0; i < sample_count; ++i) {
        samples[i] = make_sample(corpus, i);
    }

    struct library lib = open_library(operation);
    uint64_t digest = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < sample_count; ++i) {
        struct bytes result = invoke(&lib, &samples[i]);
        check_result(operation, &samples[i], &result);
        digest = hash_bytes(digest, &result);
        release(&lib, result);
    }

    uint64_t timed_digest = digest;
    uint64_t start = process_cpu_ns();
    for (uint64_t i = 0; i < iterations; ++i) {
        size_t index = i % sample_count;
        struct bytes result = invoke(&lib, &samples[index]);
        timed_digest = mix_byte(timed_digest, (unsigned char)result.size);
        if (result.size) {
            size_t pos = (i / sample_count) % result.size;
            timed_digest = mix_byte(timed_digest, (unsigned char)result.start[pos]);
        }
        release(&lib, result);
    }
    uint64_t elapsed = process_cpu_ns() - start;

    printf("%" PRIu64 "\t%lu\t%016" PRIx64 "\t%016" PRIx64 "\n",
           elapsed, peak_rss_kib(), digest, timed_digest);
    close_library(&lib);
    for (size_t i = 0; i < sample_count; ++i) {
        free(samples[i].text.start);
        free(samples[i].json.start);
    }
    return EXIT_SUCCESS;
}
