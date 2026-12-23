#include <algorithm>
#include <cstdio>
#include <ctime>
int main(int argc, char **argv) {
  if (argc != 2)
    return 2;
  FILE *in = std::fopen(argv[1], "rb");
  if (!in)
    return 1;
  char buf[32768];
  size_t total = 0;
  auto start = std::clock();
  for (int r = 0; r < 6; ++r) {
    std::rewind(in);
    while (size_t n = std::fread(buf, 1, sizeof buf, in))
      total += std::count(buf, buf + n, '\n');
    if (std::ferror(in))
      return 1;
  }
  auto stop = std::clock();
  std::printf("%zu,%.3f\n", total, 1000. * (stop - start) / CLOCKS_PER_SEC);
  return std::fclose(in);
}
