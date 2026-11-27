/* The game's tunes, one by one, from the sound board alone: what the main board sends at power
 * on (00, a0 00 01), then a0 10 NN, NN from FIRST to LAST, each SECONDS long, to OUT_DIR/music_NN.wav.
 *   sound_jukebox DATA_DIR OUT_DIR [FIRST LAST SECONDS]
 * (a0 10 00 is the attract's tune, 0e the stage select's, 04 a stage's, 06 game over) */
#include <cstdio>
#include <cstdlib>
#include <string>
#include "sound_board.h"

static void wav(const std::string &path, const std::vector<int16_t> &s)
{
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) { printf("cannot write %s\n", path.c_str()); return; }
  auto put32 = [&](uint32_t v) { uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}; fwrite(b, 1, 4, f); };
  auto put16 = [&](uint16_t v) { uint8_t b[2] = {uint8_t(v), uint8_t(v >> 8)}; fwrite(b, 1, 2, f); };
  const uint32_t bytes = uint32_t(s.size() * 2);
  fwrite("RIFF", 1, 4, f); put32(36 + bytes); fwrite("WAVEfmt ", 1, 8, f); put32(16); put16(1); put16(2);
  put32(Model2Sound::SAMPLE_RATE); put32(Model2Sound::SAMPLE_RATE * 4); put16(4); put16(16);
  fwrite("data", 1, 4, f); put32(bytes);
  for (int16_t v : s) put16(uint16_t(v));
  fclose(f);
}

int main(int argc, char **argv)
{
  if (argc < 3) { printf("usage: sound_jukebox DATA_DIR OUT_DIR [FIRST LAST SECONDS]\n"); return 2; }
  std::string data = argv[1];
  if (!data.empty() && data.back() != '/') data += '/';
  const int first = argc > 3 ? int(strtol(argv[3], nullptr, 0)) : 0, last = argc > 4 ? int(strtol(argv[4], nullptr, 0)) : 0x1f;
  const int seconds = argc > 5 ? atoi(argv[5]) : 60;
  for (int n = first; n <= last; n++)
  {
    static Model2Sound s;
    if (!s.load(data)) { printf("cannot read the sound data in %s\n", data.c_str()); return 1; }
    s.reset();
    const uint64_t R = Model2Sound::SAMPLE_RATE;
    auto send = [&](std::initializer_list<int> bytes) { for (int b : bytes) { s.run_to(s.generated + 200); s.midi(uint8_t(b)); } };
    s.run_to(R * 11);                                    /* as the game: its first bytes some 11 s after power on */
    send({0x00, 0xa0, 0x00, 0x01});
    s.run_to(s.generated + R / 4);
    send({0xa0, 0x10, n});
    s.out.clear();
    s.run_to(s.generated + R * seconds);
    int peak = 0;
    for (int16_t v : s.out) peak = std::max(peak, std::abs(int(v)));
    char name[64];
    snprintf(name, sizeof name, "/music_%02x.wav", n);
    wav(argv[2] + std::string(name), s.out);
    printf("music %02x: peak %d\n", n, peak);
  }
  return 0;
}
