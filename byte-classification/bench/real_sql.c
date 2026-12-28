#define _POSIX_C_SOURCE 200809L

#include <dirent.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sqlite3.h"

static void fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    exit(EXIT_FAILURE);
}

static void check(sqlite3 *db, int actual, int expected)
{
    if (actual != expected) {
        fail(sqlite3_errmsg(db));
    }
}

static uint64_t cpu_ns(void)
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
    fail("VmHWM missing from process status");
    return 0;
}

static void insert(sqlite3 *db, sqlite3_stmt *stmt, const char *text, size_t size)
{
    check(db, sqlite3_bind_text64(stmt, 1, text, size, SQLITE_STATIC, SQLITE_UTF8), SQLITE_OK);
    check(db, sqlite3_step(stmt), SQLITE_DONE);
    check(db, sqlite3_reset(stmt), SQLITE_OK);
    check(db, sqlite3_clear_bindings(stmt), SQLITE_OK);
}

static void insert_contents(sqlite3 *db, sqlite3_stmt *stmt, FILE *file, int by_line)
{
    if (by_line) {
        char *line = NULL;
        size_t capacity = 0;
        ssize_t size;
        while ((size = getline(&line, &capacity, file)) >= 0) {
            insert(db, stmt, line, (size_t)size);
        }
        if (ferror(file)) {
            fail("cannot read source lines");
        }
        free(line);
        return;
    }

    if (fseek(file, 0, SEEK_END) != 0) {
        fail("cannot seek to source file end");
    }
    long end = ftell(file);
    if (end < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fail("cannot determine source file size");
    }
    size_t size = (size_t)end;
    char *contents = malloc(size + 1);
    if (!contents || fread(contents, 1, size, file) != size) {
        fail("cannot read source file");
    }
    contents[size] = '\0';
    insert(db, stmt, contents, size);
    free(contents);
}

static int is_source(const struct dirent *entry)
{
    const char *dot = strrchr(entry->d_name, '.');
    return dot && (strcmp(dot, ".c") == 0 || strcmp(dot, ".h") == 0);
}

static void populate(sqlite3 *db, const char *directory, int by_line)
{
    const char *create = "CREATE TABLE corpus(body TEXT); BEGIN;";
    check(db, sqlite3_exec(db, create, NULL, NULL, NULL), SQLITE_OK);
    sqlite3_stmt *stmt = NULL;
    const char *sql = "INSERT INTO corpus(body) VALUES (?1)";
    check(db, sqlite3_prepare_v2(db, sql, -1, &stmt, NULL), SQLITE_OK);

    struct dirent **files;
    int count = scandir(directory, &files, is_source, alphasort);
    if (count <= 0) {
        fail("cannot find C sources in corpus");
    }
    for (int i = 0; i < count; ++i) {
        char *path = sqlite3_mprintf("%s/%s", directory, files[i]->d_name);
        if (!path) {
            fail("cannot allocate source path");
        }
        FILE *file = fopen(path, "rb");
        if (!file) {
            fail("cannot open a source file");
        }
        insert_contents(db, stmt, file, by_line);
        fclose(file);
        sqlite3_free(path);
        free(files[i]);
    }
    free(files);
    sqlite3_finalize(stmt);
    check(db, sqlite3_exec(db, "COMMIT", NULL, NULL, NULL), SQLITE_OK);
}

static uint64_t evaluate(sqlite3 *db, sqlite3_stmt *query, uint64_t digest)
{
    check(db, sqlite3_step(query), SQLITE_ROW);
    const unsigned char *result = sqlite3_column_text(query, 0);
    if (!result) {
        fail("SQLite returned no aggregate");
    }
    while (*result) {
        digest = (digest ^ *result++) * UINT64_C(1099511628211);
    }
    check(db, sqlite3_reset(query), SQLITE_OK);
    return digest;
}

int main(int argc, char **argv)
{
    if (argc != 4 || (strcmp(argv[1], "files") && strcmp(argv[1], "lines"))
        || strcmp(argv[2], "sqlite-source")) {
        fail("usage: bin files|lines sqlite-source iterations");
    }
    char *end = NULL;
    uint64_t iterations = strtoull(argv[3], &end, 10);
    if (!*argv[3] || *end || argv[3][0] == '-') {
        fail("invalid iteration count");
    }
    const char *source = getenv("BENCH_SQLITE_SOURCE");
    if (!source) {
        fail("BENCH_SQLITE_SOURCE must name the SQLite src directory");
    }

    sqlite3 *db = NULL;
    int status = sqlite3_open(":memory:", &db);
    check(db, status, SQLITE_OK);
    populate(db, source, strcmp(argv[1], "lines") == 0);

    const char *sql = "SELECT printf('%lld:%lld', count(*), "
                      "sum(instr(lower(body), 'sqlite3_malloc') > 0)) FROM corpus";
    sqlite3_stmt *query = NULL;
    check(db, sqlite3_prepare_v2(db, sql, -1, &query, NULL), SQLITE_OK);
    uint64_t digest = evaluate(db, query, UINT64_C(14695981039346656037));
    uint64_t timed_digest = digest;
    uint64_t start = cpu_ns();
    for (uint64_t i = 0; i < iterations; ++i) {
        timed_digest = evaluate(db, query, timed_digest);
    }
    uint64_t elapsed = cpu_ns() - start;

    printf("%" PRIu64 "\t%lu\t%016" PRIx64 "\t%016" PRIx64 "\n",
           elapsed, peak_rss_kib(), digest, timed_digest);
    sqlite3_finalize(query);
    sqlite3_close(db);
    return EXIT_SUCCESS;
}
