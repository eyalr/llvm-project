#include "sqlite-api.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int sqlite3_exec(sqlite3 *, const char *, int (*)(void *, int, char **, char **),
                 void *, char **);
const unsigned char *sqlite3_column_text(sqlite3_stmt *, int);

struct query {
  const char *name;
  const char *sql;
  int sorting;
};

static const struct query cases[] = {
    {"single_index", "SELECT a FROM t2 ORDER BY b,c,d,e,f", 0},
    {"single_prefix", "SELECT a FROM t2 ORDER BY b,c,d,e,+f", 1},
    {"single_sort", "SELECT a FROM t2 ORDER BY +b,+c,+d,+e,+f", 1},
    {"join_index", "SELECT name FROM album CROSS JOIN track USING (aid) ORDER BY title, tn", 0},
    {"join_sort", "SELECT name FROM album JOIN track USING (aid) ORDER BY +title, +tn", 1},
    {"wide_index", NULL, 0},
    {"wide_prefix", NULL, 1},
    {"wide_sort", NULL, 1},
};

static void fail(sqlite3 *db, const char *context) {
  fprintf(stderr, "%s: %s\n", context, sqlite3_errmsg(db));
  exit(EXIT_FAILURE);
}

static void exec_sql(sqlite3 *db, const char *sql) {
  if (sqlite3_exec(db, sql, NULL, NULL, NULL) != SQLITE_OK)
    fail(db, sql);
}

/* The short fixtures use SQLite orderby1 1.0 and orderby6 1.31. */
static void setup(sqlite3 *db) {
  exec_sql(db,
      "BEGIN;"
      "CREATE TABLE album(aid INTEGER PRIMARY KEY, title TEXT UNIQUE NOT NULL);"
      "CREATE TABLE track(tid INTEGER PRIMARY KEY, aid INTEGER NOT NULL REFERENCES album,"
                         "tn INTEGER NOT NULL, name TEXT, UNIQUE(aid,tn));"
      "INSERT INTO album VALUES(1,'1-one'),(2,'2-two'),(3,'3-three');"
      "INSERT INTO track VALUES(NULL,1,1,'one-a'),(NULL,2,2,'two-b'),(NULL,3,3,'three-c'),"
                             "(NULL,1,3,'one-c'),(NULL,2,1,'two-a'),(NULL,3,1,'three-a');"
      "ANALYZE;"
      "CREATE TABLE t2(a,b,c,d,e,f,PRIMARY KEY(b,c,d,e,f));"
      "WITH RECURSIVE cnt(x) AS (VALUES(0) UNION ALL SELECT x+1 FROM cnt WHERE x<242)"
      " INSERT INTO t2 SELECT x,x%3,(x/3)%3,(x/9)%3,(x/27)%3,(x/81)%3 FROM cnt;"
      "COMMIT;");
  char ddl[1024] = "CREATE TABLE wide(";
  char index[1024] = "CREATE INDEX wide_order ON wide(";
  for (unsigned column = 1; column <= 40; ++column) {
    char fragment[20];
    snprintf(fragment, sizeof(fragment), "c%u%s", column, column < 40 ? "," : ");");
    strcat(ddl, fragment);
    strcat(index, fragment);
  }
  exec_sql(db, ddl);
  exec_sql(db, index);
  exec_sql(db,
      "WITH RECURSIVE cnt(x) AS (VALUES(0) UNION ALL SELECT x+1 FROM cnt WHERE x<255)"
      " INSERT INTO wide(c1,c2) SELECT x%4,(x/4)%4 FROM cnt;");
}

static const char *query_sql(const struct query *q, char generated[1024]) {
  if (q->sql)
    return q->sql;
  strcpy(generated, "SELECT c1 FROM wide ORDER BY ");
  int sorted = strcmp(q->name, "wide_sort") == 0;
  int prefix = strcmp(q->name, "wide_prefix") == 0;
  for (unsigned column = 1; column <= 40; ++column) {
    char fragment[20];
    snprintf(fragment, sizeof(fragment), "%sc%u%s", sorted || (prefix && column == 40)
             ? "+" : "", column, column < 40 ? "," : "");
    strcat(generated, fragment);
  }
  return generated;
}

static sqlite3_stmt *prepare(sqlite3 *db, const char *sql) {
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK || !stmt)
    fail(db, sql);
  return stmt;
}

static uint64_t plan_digest(sqlite3 *db, const struct query *q, const char *sql,
                            int show) {
  char explain[1100];
  snprintf(explain, sizeof(explain), "EXPLAIN QUERY PLAN %s", sql);
  sqlite3_stmt *stmt = prepare(db, explain);
  uint64_t digest = UINT64_C(14695981039346656037);
  unsigned rows = 0;
  int rc;
  int sorting = 0;
  while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    const unsigned char *detail = sqlite3_column_text(stmt, 3);
    if (!detail)
      fail(db, explain);
    rows++;
    sorting |= strstr((const char *)detail, "ORDER BY") != NULL;
    for (unsigned col = 0; col < 4; ++col) {
      const unsigned char *field = sqlite3_column_text(stmt, col);
      if (!field)
        fail(db, explain);
      for (; *field; ++field)
        digest = (digest ^ *field) * UINT64_C(1099511628211);
      digest = (digest ^ 255) * UINT64_C(1099511628211);
    }
    if (show)
      printf("%s\t%d\t%d\t%d\t%s\n", q->name, sqlite3_column_int(stmt, 0),
             sqlite3_column_int(stmt, 1), sqlite3_column_int(stmt, 2), detail);
  }
  if (rc != 101 || !rows || sorting != q->sorting || sqlite3_finalize(stmt) != SQLITE_OK)
    fail(db, explain);
  return digest;
}

static uint64_t cpu_ns(void) {
  struct timespec now;
  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &now))
    exit(EXIT_FAILURE);
  return UINT64_C(1000000000) * now.tv_sec + now.tv_nsec;
}

static unsigned long peak_rss_kib(void) {
  FILE *status = fopen("/proc/self/status", "r");
  char line[256];
  unsigned long peak;
  if (!status)
    exit(EXIT_FAILURE);
  while (fgets(line, sizeof(line), status)) {
    if (sscanf(line, "VmHWM: %lu kB", &peak) == 1) {
      fclose(status);
      return peak;
    }
  }
  fclose(status);
  exit(EXIT_FAILURE);
}

int main(int argc, char **argv) {
  if (argc != 3)
    return EXIT_FAILURE;
  size_t n = sizeof(cases) / sizeof(*cases);
  const struct query *q = NULL;
  for (size_t i = 0; i < n; ++i)
    if (strcmp(argv[1], cases[i].name) == 0)
      q = &cases[i];
  if (!q)
    return EXIT_FAILURE;
  sqlite3 *db;
  if (sqlite3_open(":memory:", &db) != SQLITE_OK)
    fail(db, "sqlite3_open");
  setup(db);
  char generated[1024];
  const char *sql = query_sql(q, generated);
#ifdef VERIFY_PREPARE_PATH
  if (sqlite3_finalize(prepare(db, sql)) != SQLITE_OK)
    fail(db, sql);
  return sqlite3_close(db) != SQLITE_OK;
#endif
  uint64_t digest = plan_digest(db, q, sql, strcmp(argv[2], "plan") == 0);
  if (strcmp(argv[2], "plan") != 0) {
    char *end;
    errno = 0;
    unsigned long count = strtoul(argv[2], &end, 10);
    if (errno || *end || !count)
      return EXIT_FAILURE;
    uint64_t start = cpu_ns();
    for (unsigned long i = 0; i < count; ++i)
      if (sqlite3_finalize(prepare(db, sql)) != SQLITE_OK)
        fail(db, sql);
    uint64_t elapsed = cpu_ns() - start;
    printf("%" PRIu64 "\t%lu\t%016" PRIx64 "\n", elapsed, peak_rss_kib(), digest);
  }
  return sqlite3_close(db) != SQLITE_OK;
}
