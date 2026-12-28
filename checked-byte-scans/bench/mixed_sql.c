#define _POSIX_C_SOURCE 200809L

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sqlite3.h"

static void check(sqlite3 *db, int actual, int expected)
{
    if (actual != expected) {
        fprintf(stderr, "SQLite status %d: %s\n", actual, sqlite3_errmsg(db));
        exit(EXIT_FAILURE);
    }
}

static uint64_t cpu_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
    return UINT64_C(1000000000) * (uint64_t)ts.tv_sec + (uint64_t)ts.tv_nsec;
}

static unsigned long peak_rss_kib(void)
{
    FILE *status = fopen("/proc/self/status", "r");
    if (!status) {
        perror("process status");
        exit(EXIT_FAILURE);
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
    fprintf(stderr, "VmHWM missing from process status\n");
    exit(EXIT_FAILURE);
}

static uint64_t evaluate(sqlite3 *db, sqlite3_stmt *query, uint64_t digest)
{
    check(db, sqlite3_step(query), SQLITE_ROW);
    const unsigned char *result = sqlite3_column_text(query, 0);
    if (!result) {
        check(db, SQLITE_NOMEM, SQLITE_OK);
    }
    while (*result) {
        digest = (digest ^ *result++) * UINT64_C(1099511628211);
    }
    check(db, sqlite3_reset(query), SQLITE_OK);
    return digest;
}

int main(int argc, char **argv)
{
    if (argc != 4 || strcmp(argv[1], "query") || strcmp(argv[2], "mixed")) {
        fprintf(stderr, "usage: %s query mixed iterations\n", argv[0]);
        return EXIT_FAILURE;
    }
    char *end = NULL;
    uint64_t iterations = strtoull(argv[3], &end, 10);
    if (!*argv[3] || *end || argv[3][0] == '-') {
        fprintf(stderr, "invalid iteration count\n");
        return EXIT_FAILURE;
    }

    sqlite3 *db = NULL;
    int status = sqlite3_open(":memory:", &db);
    check(db, status, SQLITE_OK);
    static const char populate[] =
        "CREATE TABLE events(severity TEXT, message TEXT, payload TEXT);"
        "WITH RECURSIVE ids(id) AS (VALUES(0) UNION ALL SELECT id+1 FROM ids WHERE id<767),"
        " raw(severity, message) AS ("
        "   SELECT CASE WHEN id%9=0 THEN 'DEBUG' WHEN id%7=0 THEN 'WARN' ELSE 'INFO' END,"
        "     printf('%s request %s /api/v1/reports/%04d HTTP/1.1 status=%d host=cache-%02d region=%s latency_us=%d %s',"
        "       CASE WHEN id%4=0 THEN 'API' ELSE 'worker' END,"
        "       CASE WHEN id%5=0 THEN 'POST' ELSE 'GET' END,"
        "       id, CASE WHEN id%7=0 THEN 503 ELSE 200 END, id%32,"
        "       CASE id%4 WHEN 0 THEN 'Montréal' WHEN 1 THEN '東京' WHEN 2 THEN 'London' ELSE 'Austin' END,"
        "       121+(id*81)%27000,"
        "       CASE id%4"
        "         WHEN 0 THEN 'client=mobile client_version=2026 os=ios operation=refresh-cache origin=internal'"
        "         WHEN 1 THEN 'service=notification request_id=6d12f session=active content_type=application/json'"
        "         WHEN 2 THEN 'message=' || char(34) || 'Cache hit at edge' || char(34) || char(10) || 'retry=none'"
        "         ELSE 'source=' || char(92) || 'jobs' || char(92) || 'reports target=daily generation=complete'"
        "       END) FROM ids)"
        "INSERT INTO events SELECT severity,message,json_object('message',message) FROM raw;";
    check(db, sqlite3_exec(db, populate, NULL, NULL, NULL), SQLITE_OK);

    static const char sql[] =
        "SELECT printf('%d:%d:%d:%d:%d', count(*),"
        "  sum(instr(lower(message), 'request') > 0),"
        "  sum(instr(upper(message), 'CACHE') > 0),"
        "  sum(length(json_extract(payload, '$.message'))),"
        "  sum(length(json_quote(message))))"
        "FROM events WHERE severity <> 'DEBUG'";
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
