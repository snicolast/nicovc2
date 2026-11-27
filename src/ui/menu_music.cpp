#include "menu_music.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"
#include "../common/files.h"

namespace {

uint32_t le32(const uint8_t *p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint16_t le16(const uint8_t *p) { return uint16_t(p[0] | p[1] << 8); }

/* 16-bit PCM, one or two channels */
bool decode_wav(const std::vector<uint8_t> &b, std::vector<float> &pcm, int &rate)
{
  if (b.size() < 12 || memcmp(b.data(), "RIFF", 4) != 0 || memcmp(b.data() + 8, "WAVE", 4) != 0) return false;
  int channels = 0, bits = 0, format = 0;
  for (size_t p = 12; p + 8 <= b.size();)
  {
    size_t size = le32(&b[p + 4]), body = p + 8;
    size = std::min(size, b.size() - body);
    if (memcmp(&b[p], "fmt ", 4) == 0 && size >= 16)
    {
      format = le16(&b[body]); channels = le16(&b[body + 2]); rate = int(le32(&b[body + 4])); bits = le16(&b[body + 14]);
      if (format == 0xFFFE && size >= 26) format = le16(&b[body + 24]);   /* extensible: the real format */
    }
    else if (memcmp(&b[p], "data", 4) == 0)
    {
      if (format != 1 || bits != 16 || channels < 1 || channels > 2 || rate < 8000 || rate > 192000) return false;
      const size_t frames = size / (size_t(channels) * 2);
      pcm.resize(frames * 2);
      for (size_t i = 0; i < frames; i++)
      {
        const uint8_t *s = &b[body + i * size_t(channels) * 2];
        const float l = float(int16_t(le16(s))) / 32768.0f, r = channels == 2 ? float(int16_t(le16(s + 2))) / 32768.0f : l;
        pcm[i * 2] = l; pcm[i * 2 + 1] = r;
      }
      return frames > 0;
    }
    p = body + size + (size & 1);
  }
  return false;
}

bool decode_mp3(const std::vector<uint8_t> &b, std::vector<float> &pcm, int &rate)
{
  size_t pos = 0;
  if (b.size() > 10 && memcmp(b.data(), "ID3", 3) == 0)          /* an ID3v2 tag is skipped whole */
    pos = 10 + (size_t(b[6] & 0x7F) << 21 | size_t(b[7] & 0x7F) << 14 | size_t(b[8] & 0x7F) << 7 | size_t(b[9] & 0x7F));
  static mp3dec_t dec;
  mp3dec_init(&dec);
  rate = 0;
  std::vector<mp3d_sample_t> frame(MINIMP3_MAX_SAMPLES_PER_FRAME);
  while (pos < b.size())
  {
    mp3dec_frame_info_t info{};
    const int n = mp3dec_decode_frame(&dec, b.data() + pos, int(std::min<size_t>(b.size() - pos, 1 << 20)), frame.data(), &info);
    if (info.frame_bytes == 0) break;
    pos += size_t(info.frame_bytes);
    if (n <= 0 || info.hz <= 0) continue;
    if (!rate) rate = info.hz;
    if (info.hz != rate) continue;                               /* a stray frame at another rate */
    for (int i = 0; i < n; i++)
    {
      const float l = float(frame[size_t(i) * info.channels]) / 32768.0f;
      pcm.push_back(l);
      pcm.push_back(info.channels > 1 ? float(frame[size_t(i) * info.channels + 1]) / 32768.0f : l);
    }
  }
  return rate > 0 && !pcm.empty();
}

}  // namespace

bool MenuMusic::load(const char *path)
{
  std::vector<uint8_t> bytes;
  if (!files::read(path, bytes) || bytes.empty() || bytes.size() >= (size_t(256) << 20)) return false;
  std::vector<float> pcm;
  int rate = 0;
  if (!decode_wav(bytes, pcm, rate)) { pcm.clear(); if (!decode_mp3(bytes, pcm, rate)) return false; }
  pcm_ = std::move(pcm);
  rate_ = rate;
  ready_.store(true, std::memory_order_release);
  return true;
}

bool MenuMusic::open(const std::string &res_dir)
{
  if (loader_.joinable() || ready_) return true;
  for (const std::string &path : {std::string("third_party/menu/music.mp3"), std::string("third_party/menu/music.wav"), res_dir + "/menu/music.mp3"})
  {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) continue;
    fclose(f);
    path_ = path;
    loader_ = std::thread([this] {
      if (load(path_.c_str())) printf("menu: music %s (%.0f s at %d Hz)\n", path_.c_str(), double(pcm_.size() / 2) / rate_, rate_);
      else printf("menu: could not read the music %s: it is not a 16-bit WAV or an MP3\n", path_.c_str());
    });
    return true;
  }
  return false;
}

void MenuMusic::close()
{
  if (loader_.joinable()) loader_.join();
}

void MenuMusic::mix(std::vector<int16_t> &samples, float game_gain, Limiter &limiter)
{
  const bool have = ready();
  const size_t n = have ? pcm_.size() / 2 : 0;
  const double step = have ? double(rate_) / 44100.0 : 0;
  const float up = 1.0f / 44100.0f, down = 2.0f / 44100.0f;      /* a second to come in, half a second to go */
  for (size_t i = 0; i + 1 < samples.size(); i += 2)
  {
    const bool want = want_ && have;
    level_ = want ? std::min(1.0f, level_ + up) : std::max(0.0f, level_ - down);
    float music[2] = {0, 0};
    if (level_ > 0 && n)
    {
      const size_t a = size_t(pos_) % n, b = (a + 1) % n;          /* the end runs into the start: it loops */
      const float t = float(pos_ - std::floor(pos_));
      for (int c = 0; c < 2; c++) music[c] = (pcm_[a * 2 + c] + (pcm_[b * 2 + c] - pcm_[a * 2 + c]) * t) * 32767.0f * gain_ * level_;
      pos_ += step;
      if (pos_ >= double(n)) pos_ -= double(n);
    }
    const float game = game_gain * (1.0f - level_);
    limiter.run(float(samples[i]) * game + music[0], float(samples[i + 1]) * game + music[1], samples[i], samples[i + 1]);
  }
}
