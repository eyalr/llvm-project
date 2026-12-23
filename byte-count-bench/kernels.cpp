#include <algorithm>
#include <cstddef>
#include <cstdint>
using B = unsigned char;
using U = size_t;
#define FN(name) U name(const B *p, U n, B x)
extern "C" {
FN(lines) {
  U r = 0;
  for (U i = 0; i < n; i++)
    r += p[i] == 10;
  return r;
}
FN(bytes) {
  U r = 0;
  for (U i = 0; i < n; i++)
    r += p[i] == x;
  return r;
}
FN(stdcount) { return std::count(p, p + n, x); }
FN(differs) {
  U r = 0;
  for (U i = 0; i < n; i++)
    r += p[i] != x;
  return r;
}
FN(narrow) {
  unsigned r = 0;
  for (U i = 0; i < n; i++)
    r += p[i] == x;
  return r;
}
FN(bias) {
  U r = 17;
  for (U i = 0; i < n; i++)
    r += p[i] == x;
  return r;
}
FN(sums) {
  U r = 0;
  for (U i = 0; i < n; i++)
    r += p[i];
  return r;
}
FN(stride) {
  U r = 0;
  for (U i = 0; i < n; i += 2)
    r += p[i] == x;
  return r;
}
FN(multi) {
  U r = 0, s = 0;
  for (U i = 0; i < n; i++) {
    r += p[i] == x;
    s += p[i];
  }
  return r * s;
}
FN(above) {
  U r = 0;
  for (U i = 0; i < n; i++)
    r += p[i] > x;
  return r;
}
FN(two) {
  U r = 0;
  for (U i = 0; i < n; i++)
    r += p[i] == p[n - 1 - i];
  return r;
}
FN(fixed) {
  U r = 0;
  for (U i = 0; i < 16; i++)
    r += p[i] == x;
  return r;
}
FN(signedlt) {
  U r = 0;
  for (U i = 0; i < n; i++)
    r += (int8_t)p[i] < (int8_t)x;
  return r;
}
FN(narrowge) {
  unsigned r = 0;
  for (U i = 0; i < n; i++)
    r += p[i] >= x;
  return r;
}
}
extern "C" {
FN(page4k) {
  U r = 0;
  for (U i = 0; i < 4096; i++)
    r += p[i] == 10;
  return r;
}
FN(block64) {
  U r = 0;
  for (U i = 0; i < 64; i++)
    r += p[i] == 10;
  return r;
}
FN(bounded) {
  n = (n & 4095) + 256;
  U r = 0;
  for (U i = 0; i < n; i++)
    r += p[i] == 10;
  return r;
}
}
