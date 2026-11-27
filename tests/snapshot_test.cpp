/* F9 snapshots (src/video/snapshot.h): a chunk that did not change is the same one from frame
 * to frame, the ring keeps the frames before the key and takes the ones after it, and the file
 * gives back the same bytes, each different chunk written once. */
#include "snapshot.h"
#include "../common/files.h"
#include <cstdio>
#include <cstring>
#include <string>

static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

static std::vector<uint8_t> bytes_of(const snapshot::Part &p, size_t size)
{
  std::vector<uint8_t> out(size, 0xee);
  snapshot::join(p, out.data(), size);
  return out;
}

int main()
{
  using namespace snapshot;
  /* a RAM of 3.5 chunks; one byte of its second chunk changes */
  std::vector<uint8_t> ram(CHUNK * 3 + CHUNK / 2);
  for (size_t i = 0; i < ram.size(); i++) ram[i] = uint8_t(i * 7 + 3);
  const Part a = cut(ram.data(), ram.size(), nullptr);
  check(a.size() == 4 && a[3]->size() == CHUNK / 2, "cut in 4 KB chunks, the last one shorter");
  check(bytes(a) == ram.size() && bytes_of(a, ram.size()) == ram, "joined back, the same bytes");
  ram[CHUNK + 5] ^= 0xff;
  const Part b = cut(ram.data(), ram.size(), &a);
  check(b[0] == a[0] && b[2] == a[2] && b[3] == a[3], "unchanged chunks shared with the frame before");
  check(b[1] != a[1] && bytes_of(b, ram.size()) == ram, "the changed chunk new");

  /* the ring: 5 before, 3 after */
  Recorder r;
  r.before = 5; r.after = 3;
  r.names = {"ram"}; r.sizes = {ram.size()};
  auto frame = [&](uint64_t n) {
    ram[0] = uint8_t(n);
    Frame f;
    f.regs.frame = n; f.regs.geo_read_start = uint32_t(n * 4); f.regs.xhout = 0x1234;
    f.parts.push_back(cut(ram.data(), ram.size(), r.last(0)));
    return f;
  };
  bool done = false;
  for (uint64_t n = 1; n <= 20; n++) done = r.add(frame(n)) || done;
  check(!done && r.ring.size() == 5 && r.ring.front().regs.frame == 16, "without F9 only the last frames are kept");
  r.mark(20);
  check(r.recording(), "F9 starts taking the frames after it");
  r.mark(21);
  check(r.marked == 20, "a second F9 meanwhile is ignored");
  check(!r.add(frame(21)) && !r.add(frame(22)), "not done before the frames after it");
  check(r.add(frame(23)), "done with the last one");
  const Film film = r.film();
  check(film.frames.size() == 8 && film.frames.front().regs.frame == 16 && film.frames.back().regs.frame == 23 && film.marked == 20,
        "the film: 5 frames up to F9 and 3 after");
  check(!r.recording() && r.ring.size() == 5, "the ring goes on afterwards");

  /* the file */
  const std::string path = "snapshot_test.vc2s";
  check(write(path, film), "written");
  Film back;
  std::string error;
  check(read(path, back, error), error.c_str());
  check(back.names == film.names && back.sizes == film.sizes && back.marked == 20 && back.frames.size() == film.frames.size(), "the same layout");
  bool same = back.frames.size() == film.frames.size();
  for (size_t i = 0; same && i < film.frames.size(); i++)
  {
    const Frame &x = film.frames[i], &y = back.frames[i];
    same = x.regs.frame == y.regs.frame && x.regs.geo_read_start == y.regs.geo_read_start && y.regs.xhout == 0x1234 &&
           bytes_of(x.parts[0], ram.size()) == bytes_of(y.parts[0], ram.size());
  }
  check(same, "every frame back with the same registers and bytes");
  if (FILE *f = fopen(path.c_str(), "rb"))
  {
    fseek(f, 0, SEEK_END);
    /* 8 frames of 3.5 chunks: the first chunk differs in each (8), the other three are shared */
    check(ftell(f) < long(CHUNK * 12), "each different chunk written once");
    fclose(f);
  }
  {
    std::vector<uint8_t> d = files::read(path);
    if (d.size() > 10) d.resize(d.size() - 10);
    if (FILE *f = fopen(path.c_str(), "wb")) { fwrite(d.data(), 1, d.size(), f); fclose(f); }
  }
  check(!read(path, back, error) && back.frames.empty(), "a file cut short is refused");
  remove(path.c_str());

  if (failures) { printf("%d failed\n", failures); return 1; }
  printf("snapshot: all passed\n");
  return 0;
}
