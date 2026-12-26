#define _GNU_SOURCE
#include "sqlite3.h"
#include <assert.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

typedef struct {
  sqlite3 *db;
  sqlite3_stmt *q[3];
  int (*step)(sqlite3_stmt *);
  int (*reset)(sqlite3_stmt *);
  int (*bind)(sqlite3_stmt *, int, int);
  int (*column)(sqlite3_stmt *, int);
} Lib;

static long tick(void) {
  struct timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return t.tv_sec * 1000000000L + t.tv_nsec;
}
static void init(Lib *l, char *path) {
  void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  assert(h);
#define GET(var, fn)                                                           \
  typeof(&sqlite3_##fn) var = dlsym(h, "sqlite3_" #fn);                        \
  assert(var)
  GET(open_db, open);
  GET(exec_db, exec);
  GET(prep, prepare_v2);
  GET(step, step);
  GET(bind, bind_int);
  GET(reset, reset);
  GET(column, column_int);
  l->step = step;
  l->bind = bind;
  l->reset = reset;
  l->column = column;
  assert(open_db(":memory:", &l->db) == SQLITE_OK);
  assert(exec_db(l->db,
                 "create table t(k integer primary key,b integer,v integer);"
                 "with recursive x(i) as (values(1) union all select i+1 from "
                 "x where i<262144)"
                 "insert into t select i,(i*16381)%262144,i*5 from x;create "
                 "unique index byb on t(b);",
                 0, 0, 0) == SQLITE_OK);
  const char *sql[] = {"select v from t where k=?", "select k from t where b=?",
                       "select v from t where b=?"};
  for (int i = 0; i < 3; i++)
    assert(prep(l->db, sql[i], -1, &l->q[i], 0) == 0);
}
static uint64_t bench(Lib *l, int i, uint32_t x) {
  sqlite3_stmt *q = l->q[i];
  uint64_t sum = 0;
  for (int j = 0; j < 5000; j++) {
    x = x * 1664525u + 1013904223u;
    int id = (x >> 14) + (i == 0);
    assert(l->bind(q, 1, id) == 0);
    assert(l->step(q) == SQLITE_ROW);
    sum += l->column(q, 0);
    assert(l->reset(q) == 0);
  }
  return sum;
}
int main(int argc, char **argv) {
  Lib l[3];
  assert(argc == 4);
  for (int i = 0; i < 3; i++)
    init(&l[i], argv[i + 1]);
  for (int i = 0; i < 3; i++)
    for (int r = -3; r < 21; r++) {
      int perm[3] = {0, 1, 2};
      long dt[3];
      uint64_t val[3];
      for (int j = 2; j > 0; j--) {
        int k = rand() % (j + 1), a = perm[k];
        perm[k] = perm[j];
        perm[j] = a;
      }
      for (int j = 0; j < 3; j++) {
        int m = perm[j];
        long t = tick();
        val[m] = bench(l + m, i, r + 132);
        dt[m] = tick() - t;
      }
      assert(val[0] == val[1] && val[0] == val[2]);
      if (r >= 0)
        printf("%d %d %ld %ld %ld\n", i, r, dt[0], dt[1], dt[2]);
    }
}
