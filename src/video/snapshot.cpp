/* F9 snapshots (snapshot.h) */
#include "snapshot.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

namespace snapshot {

Part cut(const uint8_t *data, size_t size, const Part *prev)
{
  Part out;
  out.reserve((size + CHUNK - 1) / CHUNK);
  for (size_t at = 0, i = 0; at < size; at += CHUNK, i++)
  {
    const size_t n = std::min(CHUNK, size - at);
    if (prev && i < prev->size())
    {
      const Chunk &was = (*prev)[i];
      if (was->size() == n && !memcmp(was->data(), data + at, n)) { out.push_back(was); continue; }
    }
    out.push_back(std::make_shared<const std::vector<uint8_t>>(data + at, data + at + n));
  }
  return out;
}

void join(const Part &part, uint8_t *to, size_t size)
{
  size_t at = 0;
  for (const Chunk &c : part)
  {
    const size_t n = std::min(c->size(), size - at);
    memcpy(to + at, c->data(), n);
    if ((at += n) >= size) break;
  }
}

size_t bytes(const Part &part)
{
  size_t n = 0;
  for (const Chunk &c : part) n += c->size();
  return n;
}

int Film::find(const std::string &name) const
{
  for (size_t i = 0; i < names.size(); i++) if (names[i] == name) return int(i);
  return -1;
}

/* ---- the file ---- */

namespace {

struct Out
{
  FILE *f;
  bool ok = true;
  void raw(const void *p, size_t n) { ok = ok && fwrite(p, 1, n, f) == n; }
  void u8(uint8_t v) { raw(&v, 1); }
  void u16(uint16_t v) { const uint8_t b[2] = {uint8_t(v), uint8_t(v >> 8)}; raw(b, 2); }
  void u32(uint32_t v) { u16(uint16_t(v)); u16(uint16_t(v >> 16)); }
  void u64(uint64_t v) { u32(uint32_t(v)); u32(uint32_t(v >> 32)); }
};

struct In
{
  const std::vector<uint8_t> &d;
  size_t at = 0;
  bool ok = true;
  bool has(size_t n) { ok = ok && d.size() - at >= n; return ok; }
  const uint8_t *raw(size_t n) { if (!has(n)) return nullptr; const uint8_t *p = d.data() + at; at += n; return p; }
  uint8_t u8() { const uint8_t *p = raw(1); return p ? p[0] : 0; }
  uint16_t u16() { const uint8_t *p = raw(2); return p ? uint16_t(p[0] | p[1] << 8) : 0; }
  uint32_t u32() { const uint32_t lo = u16(); return lo | uint32_t(u16()) << 16; }
  uint64_t u64() { const uint64_t lo = u32(); return lo | uint64_t(u32()) << 32; }
};

const char MAGIC[8] = {'V', 'C', '2', 'S', 'N', 'A', 'P', '1'};

}

bool write(const std::string &path, const Film &film)
{
  /* each different chunk once: the same pointer, or the same bytes (all those of zeros) */
  std::map<const void *, uint32_t> by_pointer;
  std::map<std::vector<uint8_t>, uint32_t> by_bytes;
  std::vector<const std::vector<uint8_t> *> chunks;
  std::vector<std::vector<uint32_t>> refs;
  for (const Frame &fr : film.frames)
    for (const Part &part : fr.parts)
    {
      std::vector<uint32_t> &r = refs.emplace_back();
      for (const Chunk &c : part)
      {
        auto p = by_pointer.find(c.get());
        if (p == by_pointer.end())
        {
          auto [b, fresh] = by_bytes.try_emplace(*c, uint32_t(chunks.size()));
          if (fresh) chunks.push_back(c.get());
          p = by_pointer.emplace(c.get(), b->second).first;
        }
        r.push_back(p->second);
      }
    }
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) return false;
  Out o{f};
  o.raw(MAGIC, sizeof MAGIC);
  o.u32(uint32_t(CHUNK)); o.u32(uint32_t(film.names.size())); o.u32(uint32_t(chunks.size()));
  o.u32(uint32_t(film.frames.size())); o.u64(film.marked);
  for (size_t i = 0; i < film.names.size(); i++)
  {
    o.u8(uint8_t(film.names[i].size())); o.raw(film.names[i].data(), film.names[i].size());
    o.u32(uint32_t(film.sizes[i]));
  }
  for (const std::vector<uint8_t> *c : chunks) { o.u32(uint32_t(c->size())); o.raw(c->data(), c->size()); }
  size_t r = 0;
  for (const Frame &fr : film.frames)
  {
    o.u64(fr.regs.frame); o.u32(fr.regs.geo_read_start); o.u32(fr.regs.zclip); o.u32(fr.regs.videocontrol);
    o.u16(fr.regs.xhout); o.u16(fr.regs.xvout);
    for (size_t p = 0; p < fr.parts.size(); p++, r++)
      for (uint32_t id : refs[r]) o.u32(id);
  }
  const bool ok = o.ok;
  return fclose(f) == 0 && ok;
}

bool read(const std::string &path, Film &film, std::string &error)
{
  film = Film();
  FILE *f = fopen(path.c_str(), "rb");
  if (!f) { error = "cannot open " + path; return false; }
  std::vector<uint8_t> d;
  fseek(f, 0, SEEK_END);
  const long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (size > 0) { d.resize(size_t(size)); if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); }
  fclose(f);
  In in{d};
  const uint8_t *magic = in.raw(sizeof MAGIC);
  if (!magic || memcmp(magic, MAGIC, sizeof MAGIC)) { error = path + " is not a snapshot of this game"; return false; }
  const uint32_t chunk = in.u32(), parts = in.u32(), count = in.u32(), frames = in.u32();
  film.marked = in.u64();
  if (chunk != CHUNK || parts > 64) { error = path + ": unknown layout"; return false; }
  for (uint32_t i = 0; i < parts && in.ok; i++)
  {
    const uint8_t n = in.u8();
    const uint8_t *name = in.raw(n);
    film.names.push_back(name ? std::string(reinterpret_cast<const char *>(name), n) : std::string());
    film.sizes.push_back(in.u32());
  }
  std::vector<Chunk> chunks;
  for (uint32_t i = 0; i < count && in.ok; i++)
  {
    const uint32_t n = in.u32();
    const uint8_t *p = n <= CHUNK ? in.raw(n) : nullptr;
    if (!p) { in.ok = false; break; }
    chunks.push_back(std::make_shared<const std::vector<uint8_t>>(p, p + n));
  }
  for (uint32_t i = 0; i < frames && in.ok; i++)
  {
    Frame &fr = film.frames.emplace_back();
    fr.regs.frame = in.u64(); fr.regs.geo_read_start = in.u32(); fr.regs.zclip = in.u32();
    fr.regs.videocontrol = in.u32(); fr.regs.xhout = in.u16(); fr.regs.xvout = in.u16();
    for (uint32_t p = 0; p < parts && in.ok; p++)
    {
      Part &part = fr.parts.emplace_back();
      for (size_t k = 0; k < (film.sizes[p] + CHUNK - 1) / CHUNK; k++)
      {
        const uint32_t id = in.u32();
        if (!in.ok || id >= chunks.size()) { in.ok = false; break; }
        part.push_back(chunks[id]);
      }
    }
  }
  if (!in.ok) { error = path + " is cut short or damaged"; film = Film(); return false; }
  return true;
}

/* ---- the ring ---- */

bool Recorder::add(Frame &&f)
{
  ring.push_back(std::move(f));
  if (left < 0) { while (ring.size() > before) ring.pop_front(); return false; }
  return left == 0 || --left == 0;
}

void Recorder::mark(uint64_t frame)
{
  if (left >= 0) return;
  marked = frame;
  left = int(after);
}

Film Recorder::film()
{
  Film out;
  out.names = names; out.sizes = sizes; out.marked = marked;
  out.frames.assign(ring.begin(), ring.end());
  left = -1;
  while (ring.size() > before) ring.pop_front();
  return out;
}

}
