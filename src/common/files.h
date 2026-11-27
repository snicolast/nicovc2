/* Small file helpers shared by the game, the tools and the tests. */
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace files {

/* The whole file into `out`. False, with `out` empty, when it cannot be opened or read */
inline bool read(const std::string &path, std::vector<uint8_t> &out)
{
  out.clear();
  FILE *f = fopen(path.c_str(), "rb");
  if (!f) return false;
  bool ok = fseek(f, 0, SEEK_END) == 0;
  const long n = ok ? ftell(f) : -1;
  ok = n >= 0 && fseek(f, 0, SEEK_SET) == 0;
  if (ok)
  {
    out.resize(size_t(n));
    ok = fread(out.data(), 1, out.size(), f) == out.size();
  }
  fclose(f);
  if (!ok) out.clear();
  return ok;
}

inline std::vector<uint8_t> read(const std::string &path)
{
  std::vector<uint8_t> out;
  read(path, out);
  return out;
}

/* The directory of a path with its final separator ("data/program.bin" -> "data/"), or ""
 * when the path has none */
inline std::string dir_of(const std::string &path)
{
  const size_t slash = path.find_last_of("/\\");
  return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
}

/* A binary PPM picture, w x h. pixel(x, y) gives each pixel as 0x..RRGGBB (the top byte is
 * ignored). False when the file cannot be written */
template <class Pixel>
bool write_ppm(const std::string &path, int w, int h, Pixel pixel)
{
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) return false;
  fprintf(f, "P6\n%d %d\n255\n", w, h);
  std::vector<uint8_t> row(size_t(w) * 3);
  bool ok = true;
  for (int y = 0; y < h && ok; y++)
  {
    for (int x = 0; x < w; x++)
    {
      const uint32_t c = pixel(x, y);
      row[size_t(x) * 3] = uint8_t(c >> 16); row[size_t(x) * 3 + 1] = uint8_t(c >> 8); row[size_t(x) * 3 + 2] = uint8_t(c);
    }
    ok = fwrite(row.data(), 1, row.size(), f) == row.size();
  }
  return fclose(f) == 0 && ok;
}

}  // namespace files
