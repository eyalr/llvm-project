#include <algorithm>
#include <cstddef>
using B = unsigned char;
extern "C" {
size_t dynamic(const B *p, size_t n, B c) { return std::count(p, p + n, c); }
size_t guaranteed(const B *p, size_t n, B c) {
  p = (const B *)__builtin_assume_aligned(p, 32);
  return std::count(p, p + n, c);
}
size_t bounded(const B *p, size_t n, B c) {
  return std::count(p, p + (n & 511), c);
}
size_t medium(const B *p, size_t n, B c) {
  return std::count(p, p + (n & 2047), c);
}
size_t nonmatch(const B *p, size_t n, B c) {
  return std::count_if(p, p + n, [=](B b) { return b != c; });
}
}
