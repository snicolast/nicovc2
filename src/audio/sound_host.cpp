/* SoundHost (sound_host.h) */
#include "sound_host.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

bool SoundHost::start(const std::string &datadir, Model2Board &b, const char *wav_path)
{
  if (!sound.load(datadir)) return false;
  if (split)
  {
    fx.rom = sound.rom; fx.samples = sound.samples; fx.native_ok = sound.native_ok; fx.use_native = sound.use_native;
    fx.reset();
  }
  sound.reset();
  b.wiring.on_sound_byte = [](Model2Board &board, uint8_t byte, void *self) {
    SoundHost *h = static_cast<SoundHost *>(self);
    const uint64_t now = samples_at(board.time()), t = h->when(now);
    if (h->log_bytes) printf("sound byte %02x at sample %llu (frame %llu)\n", byte, (unsigned long long)t, (unsigned long long)board.frames);
    h->advance(now);
    if (h->split) { h->route(byte, t); return; }
    if (h->pending.empty() && t <= now) h->sound.midi(byte);
    else h->pending.push_back({h->pending.empty() ? t : std::max(t, h->pending.back().at + 1), 1, byte});
  };
  b.wiring.on_sound_ctx = this;
  if (wav_path)
  {
    wav = fopen(wav_path, "wb");
    if (!wav) return false;
    uint8_t header[44] = {0};
    fwrite(header, 1, 44, wav);
  }
  return on = true;
}

void SoundHost::reset()
{
  if (!on) return;
  if (split) fx.reset();
  sound.reset();
  packet_len = 0;
  pending.clear();
  held_until = 0;
}

void SoundHost::advance(uint64_t t)
{
  size_t done = 0;
  for (; done < pending.size() && pending[done].at <= t; done++)
  {
    const Pending &p = pending[done];
    sound.run_to(p.at); if (split) fx.run_to(p.at);
    if (p.to & 1) sound.midi(p.byte);
    if (p.to & 2) fx.midi(p.byte);
  }
  pending.erase(pending.begin(), pending.begin() + done);
  sound.run_to(t); if (split) fx.run_to(t);
}

void SoundHost::route(uint8_t byte, uint64_t t)
{
  if (packet_len == 0 && byte != 0xa0)
  {
    if (pending.empty() && t <= sound.generated) { sound.midi(byte); fx.midi(byte); }
    else pending.push_back({pending.empty() ? t : std::max(t, pending.back().at + 1), 3, byte});   /* after the ones still due */
    return;
  }
  packet_at[packet_len] = t;
  packet[packet_len++] = byte;                         /* held until its kind is known */
  if (packet_len < 3) return;
  const uint8_t kind = packet[1];
  /* 1 music, 2 effects, 3 both. 0x14 is an effect too: a0 14 08, sent again and again while the
   * cars blow up (FILE 1's motorway); given to both boards it played twice, harsh and too loud */
  const int to = kind == 0x10 ? 1 : kind >= 0x11 && kind <= 0x14 ? 2 : 3;
  const uint64_t late = packet_at[2] - packet_at[0];   /* each byte as far apart as it came */
  for (int i = 0; i < 3; i++) pending.push_back({packet_at[i] + late, to, packet[i]});
  packet_len = 0;
}

void SoundHost::catch_up(Model2Board &b)
{
  if (!on) return;
  const size_t before = sound.out.size();
  advance(samples_at(b.time()));
  if (split)
  {
    const size_t base = sound.out.size() - std::min(fx.out.size(), sound.out.size());   /* both ran to the same time */
    for (size_t i = 0; base + i < sound.out.size(); i++)
      sound.out[base + i] = int16_t(std::clamp(int(float(sound.out[base + i]) * music_gain + float(fx.out[i]) * fx_gain), -32768, 32767));
    fx.out.clear();
  }
  for (size_t i = before; i < sound.out.size(); i++) peak = std::max(peak, std::abs(int(sound.out[i])));
}

void SoundHost::record()
{
  if (!wav || sound.out.empty()) return;
  for (int16_t s : sound.out) { uint8_t le[2] = {uint8_t(s), uint8_t(s >> 8)}; fwrite(le, 1, 2, wav); }
  wav_samples += sound.out.size() / 2;
}

void SoundHost::finish()
{
  if (!on) return;
  drain();
  if (wav)
  {
    auto put32 = [&](uint32_t v) { uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}; fwrite(b, 1, 4, wav); };
    auto put16 = [&](uint16_t v) { uint8_t b[2] = {uint8_t(v), uint8_t(v >> 8)}; fwrite(b, 1, 2, wav); };
    const uint32_t bytes = uint32_t(wav_samples * 4);
    fseek(wav, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, wav); put32(36 + bytes); fwrite("WAVEfmt ", 1, 8, wav); put32(16); put16(1); put16(2);
    put32(Model2Sound::SAMPLE_RATE); put32(Model2Sound::SAMPLE_RATE * 4); put16(4); put16(16);
    fwrite("data", 1, 4, wav); put32(bytes);
    fclose(wav); wav = nullptr;
  }
  sound.report();
  if (split) { printf("effects board:\n"); fx.report(); }
  printf("sound: peak level %d of 32767\n", peak);
}
