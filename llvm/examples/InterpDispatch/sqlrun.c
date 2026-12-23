#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt stmt;
int sqlite3_open(const char *, sqlite3 **);
int sqlite3_exec(sqlite3 *, const char *,
                 int (*)(void *, int, char **, char **), void *, char **);
int sqlite3_prepare_v2(sqlite3 *, const char *, int, stmt **, const char **);
int sqlite3_step(stmt *);
int sqlite3_reset(stmt *);
long long sqlite3_column_int64(stmt *, int);
int sqlite3_bind_int(stmt *, int, int);
int main(int argc, char **argv) {
  sqlite3 *db;
  int train = argc > 1;
  assert(!sqlite3_open(":memory:", &db));
  char q[600];
  sprintf(
      q,
      "create table t(a integer primary key,b int,c text);with recursive "
      "cnt(x) as (values(1) union all select x+1 from cnt where x<%d) insert "
      "into t select x,x*71%%%d,printf('item%%05d',x*37%%12345) from cnt",
      train ? 5297 : 12000, train ? 757 : 913);
  assert(!sqlite3_exec(db, q, 0, 0, 0));
  const char *queries[] = {
      train ? "select sum(b) from t where b>230"
            : "select sum(b) from t where b>128",
      train
          ? "select b,sum(a) from t group by b order by sum(a) desc,b limit 19"
          : "select b,sum(a) from t group by b order by sum(a) desc,b limit 50",
      "select b from t where a=?1",
      "select sum(t.b*x.b) from t join t x on x.a=t.b+1 where t.a<=3200",
      "select count(distinct b) from t where a<=4000",
      "with recursive seq(n) as (select 1 union all select n+1 from seq where "
      "n<1600) select sum(n) from seq"};
  const char *names[] = {"scan", "sort",     "lookup",
                         "join", "distinct", "recursive"};
  int reps[] = {35, 6, 40000, 25, 30, 30};
  for (int i = 0; i < (train ? 3 : 6); i++) {
    stmt *s;
    assert(!sqlite3_prepare_v2(db, queries[i], -1, &s, 0));
    unsigned long long z = 0;
    clock_t start = clock();
    for (int j = 0; j < (train ? (i == 2 ? 10000 : 8) : reps[i]); j++) {
      if (i == 2)
        assert(!sqlite3_bind_int(s, 1, 1 + (j * 71) % (train ? 5297 : 12000)));
      int r;
      while ((r = sqlite3_step(s)) == 100)
        z = z * 33 + sqlite3_column_int64(s, 0);
      assert(r == 101 && !sqlite3_reset(s));
    }
    printf("%s %.9f %llu\n", names[i],
           (clock() - start) / (double)CLOCKS_PER_SEC, z);
  }
}
