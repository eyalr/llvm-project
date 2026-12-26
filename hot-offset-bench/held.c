#define _GNU_SOURCE
#ifndef NBYTES
#define NBYTES 8128
#endif
#include <assert.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef unsigned char B;
typedef uint64_t U;
static _Alignas(64) B buf[131072], out[131072], packed[131072];
static char js[32768];
static int nb;
static volatile U sink;
static long tick(void) {
  struct timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return t.tv_sec * 1000000000L + t.tv_nsec;
}
static const char *names[] = {
    "sum",     "matches",  "ascii",    "delims",     "digits",   "rolling",
    "maxbyte", "arrayadd", "histo",    "auto_count", "auto_sum", "auto_xor",
    "xor64",   "add64",    "max64",    "sum32",      "count64",  "findbits",
    "copy64",  "crc",      "compress", "decompress", "json",     "xxh64",
    "xxh3",    "join", "distinct", "like", "recursive", "range", "order"};
typedef U (*kernel)(const B *, B *, size_t);
typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt Stmt;
typedef struct cJSON cJSON;
typedef struct {
  kernel k[20];
  int (*compress)(const char *, char *, int, int);
  int (*decompress)(const char *, char *, int, int);
  cJSON *(*parse)(const char *);
  void (*drop)(cJSON *);
  U (*hash)(const void *, size_t, U);
  U (*h3)(const void *, size_t);
  sqlite3 *db;
  Stmt *stmt[6];
  int (*step)(Stmt *), (*reset)(Stmt *), (*bind)(Stmt *, int, int);
  long long (*column)(Stmt *, int);
} Lib;
static Lib libs[12];
static void init(Lib *l, const char *path) {
  void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  if (!h) {
    puts(dlerror());
    exit(1);
  }
  for (int i = 0; i < 20; i++) {
    l->k[i] = dlsym(h, names[i]);
    assert(l->k[i]);
  }
#define GET(f, s)                                                              \
  l->f = dlsym(h, s);                                                          \
  assert(l->f)
  GET(compress, "LZ4_compress_default");
  GET(decompress, "LZ4_decompress_safe");
  GET(parse, "cJSON_Parse");
  GET(drop, "cJSON_Delete");
  GET(hash, "XXH64");
  GET(h3, "XXH3_64bits");
  int (*open_db)(const char *, sqlite3 **) = dlsym(h, "sqlite3_open");
  int (*exec_db)(sqlite3 *, const char *,
                 int (*)(void *, int, char **, char **), void *, char **) =
      dlsym(h, "sqlite3_exec");
  int (*prepare)(sqlite3 *, const char *, int, Stmt **, const char **) =
      dlsym(h, "sqlite3_prepare_v2");
  GET(step, "sqlite3_step");
  GET(reset, "sqlite3_reset");
  GET(column, "sqlite3_column_int64");
  GET(bind, "sqlite3_bind_int");
  assert(!open_db(":memory:", &l->db));
  assert(!exec_db(
      l->db,
      "create table t(a integer primary key,b int,c text);with recursive "
      "cnt(x) as (values(1) union all select x+1 from cnt where x<12000) "
      "insert into t select x,x*71%913,printf('item%05d',x*37%12345) from cnt",
      0, 0, 0));
  const char *q[] = {
    "select sum(t.b*x.b) from t join t x on x.a=t.b+1 where t.a<=3200",
    "select count(distinct b) from t where a<=4000",
    "select count(*) from t where c like 'item03%'",
    "with recursive seq(n) as (select 1 union all select n+1 from seq where n<1600) select sum(n) from seq",
    "select sum((a*13+b)%71) from t where a between 1000 and 4500",
    "select a from t where a<=2800 order by c desc limit 25"};
  for (int j=0;j<6;j++)
    assert(!prepare(l->db, q[j], -1, l->stmt + j, 0));
}
static U bench(Lib *l, int i, int r, int loops) {
  U z = 0;
  const B *p = buf + (r & 63);
  if (i < 20) {
    for (int j = 0; j < loops; j++)
      z += l->k[i](p, out, NBYTES);
    return z;
  }
  for (int j = 0; j < loops; j++) {
    switch (i) {
    case 20:
      z += l->compress((char *)buf, (char *)out, 65536, sizeof out);
      break;
    case 21:
      z += l->decompress((char *)packed, (char *)out, nb, 65536);
      break;
    case 22: {
      void *json = l->parse(js);
      assert(json);
      l->drop(json);
      z++;
      break;
    }
    case 23:
      z += l->hash(p, 65536, 0);
      break;
    case 24:
      z += l->h3(p, 65536);
      break;
    default: {
      Stmt *stmt = l->stmt[i - 25];

      int rc;
      while ((rc = l->step(stmt)) == 100)
        z = z * 33 + l->column(stmt, 0);
      assert(rc == 101);
      l->reset(stmt);
      break;
    }
    }
  }
  return z;
}
int main(int argc, char **argv) {
  _Static_assert(sizeof(names)/sizeof(names[0])==31,"queries");
  int count = argc - 1;
  assert(count >= 2 && count <= 12);
  assert(fread(buf, 1, sizeof buf, stdin) == sizeof buf);
  strcpy(js, "[");
  for (int k = 0; k < 80; k++)
    sprintf(js + strlen(js),
            "%s{\"item\":%d,\"name\":\"example%d\",\"active\":true,\"values\":["
            "3,4,5]}",
            k ? "," : "", k, k % 17);
  strcat(js, "]");
  for (int j = 0; j < count; j++)
    init(&libs[j], argv[j + 1]);
  nb = libs[0].compress((char *)buf, (char *)packed, 65536, sizeof packed);
  assert(nb > 0);
  for (int j = 0; j < count; j++) {
    assert(libs[j].decompress((char *)packed, (char *)out, nb, 65536) ==
               65536 &&
           !memcmp(buf, out, 65536));
    assert(libs[j].compress((char *)buf, (char *)out, 65536, sizeof out) ==
               nb &&
           !memcmp(packed, out, nb));
  }
  for (int i = 25; i < 31; i++) {
    long t = tick();
    sink = bench(libs, i, 1, 5);
    long dt = tick() - t;
    int loops = 1000000 / (dt + 1) + 1;
    for (int r = -4; r < 64; r++) {
      int order[12];
      double times[12];
      U checks[12];
      for (int j = 0; j < count; j++) {
        int x = rand() % (j + 1);
        order[j] = j;
        int a = order[x];
        order[x] = j;
        order[j] = a;
      }
      for (int j = 0; j < count; j++) {
        int v = order[j];
        t = tick();
        checks[v] = bench(libs + v, i, r, loops);
        times[v] = (tick() - t) / (double)loops;
        sink = checks[v];
      }
      for (int j = 1; j < count; j++)
        assert(checks[j] == checks[0]);
      if (r >= 0) {
        printf("%s %d", names[i], r);
        for (int j = 0; j < count; j++)
          printf(" %.4f", times[j]);
        puts("");
      }
    }
  }
}
