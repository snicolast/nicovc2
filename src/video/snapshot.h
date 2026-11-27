/* F9 snapshots, as Sega Rally 2's and Lost World's, but a short film: what the video needs to
 * draw each frame again, the 30 frames up to the key and the 30 after it, in one file
 * (out/snap/snap_FRAME.vc2s, next to a picture of the window as it was, snap_FRAME.ppm).
 * `--replay FILE` plays it back (machine.h): in the window, in a loop, with the keys of
 * sdl_front.h; without one, the CPU's pictures (--shots) and the polygon lists (--poly-dump).
 *
 * A frame is the board's video registers and a few blobs of bytes (the geometrizer's own state,
 * the RAMs: VideoHost::vblank takes them just before the geometrizer runs), each cut in 4 KB
 * chunks. Most of them do not change from one frame to the next: a chunk equal to the same one
 * a frame before is that one again, so the ring of the last frames costs little, and the file
 * keeps each different chunk once.
 *
 * The file, little endian:
 *   "VC2SNAP1", u32 chunk size, u32 parts, u32 chunks, u32 frames, u64 the frame of the key
 *   each part: u8 name length, the name, u32 size
 *   each chunk: u32 length, the bytes
 *   each frame: u64 frame, u32 geo_read_start, zclip, videocontrol, u16 xhout, xvout, then for
 *               each part its chunks' numbers, one u32 for every 4 KB of its size */
#pragma once
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace snapshot {

constexpr size_t CHUNK = 4096;
using Chunk = std::shared_ptr<const std::vector<uint8_t>>;
using Part = std::vector<Chunk>;

struct Regs
{
  uint64_t frame = 0;
  uint32_t geo_read_start = 0, zclip = 0, videocontrol = 0;
  uint16_t xhout = 0, xvout = 0;
};

struct Frame
{
  Regs regs;
  std::vector<Part> parts;                 /* in the order of Film::names */
};

/* `size` bytes cut in chunks; those equal to the same chunk of `prev` (the part a frame
 * before, or null) are shared with it */
Part cut(const uint8_t *data, size_t size, const Part *prev);
/* the part's bytes again, into `to` (at most `size` of them; the rest stays as it is) */
void join(const Part &part, uint8_t *to, size_t size);
size_t bytes(const Part &part);

struct Film
{
  std::vector<std::string> names;          /* what each part is ("video", "work"...) */
  std::vector<size_t> sizes;
  std::vector<Frame> frames;
  uint64_t marked = 0;                     /* the frame on screen when F9 was pressed */

  /* the part of that name, or -1 */
  int find(const std::string &name) const;
};

bool write(const std::string &path, const Film &film);
bool read(const std::string &path, Film &film, std::string &error);

/* The ring of the last `before` frames, always; after mark(), `after` more, then the film is
 * done. */
struct Recorder
{
  size_t before = 30, after = 30;
  std::vector<std::string> names;
  std::vector<size_t> sizes;
  std::deque<Frame> ring;
  int left = -1;                           /* frames still to take after the key, -1: no key */
  uint64_t marked = 0;

  /* the newest frame, for cut()'s `prev` */
  const Part *last(size_t part) const { return ring.empty() ? nullptr : &ring.back().parts[part]; }
  /* true when this frame finished a film: take it with film() */
  bool add(Frame &&f);
  /* F9 on `frame` (the newest one in the ring); another key before the film is done is ignored */
  void mark(uint64_t frame);
  bool recording() const { return left >= 0; }
  Film film();
};

}
