/* Limiter (src/audio/limiter.h), the window's last step before the sound card: quiet sound comes
 * out as it went in (LOOKAHEAD frames later), a loud burst is brought under CEILING smoothly
 * instead of cut flat, and the gain comes back afterwards. */
#include <cmath>
#include <cstdio>
#include <vector>
#include "../src/audio/limiter.h"

static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

int main()
{
  const int N = 44100;
  std::vector<float> in(size_t(N) * 2);
  for (int i = 0; i < N; i++)                          /* a tone, a loud burst (4x) from 0.3 s to 0.4 s */
  {
    const float loud = i >= N * 3 / 10 && i < N * 4 / 10 ? 4.f : 1.f;
    in[size_t(i) * 2] = 20000.f * loud * std::sin(float(i) * 0.05f);
    in[size_t(i) * 2 + 1] = 15000.f * loud * std::cos(float(i) * 0.07f);
  }
  Limiter lim;
  std::vector<int16_t> out(in.size());
  for (int i = 0; i < N; i++) lim.run(in[size_t(i) * 2], in[size_t(i) * 2 + 1], out[size_t(i) * 2], out[size_t(i) * 2 + 1]);

  bool same = true;                                    /* before the burst: untouched, only later */
  for (int i = Limiter::LOOKAHEAD; i < N * 3 / 10 - Limiter::LOOKAHEAD; i++)
    for (int c = 0; c < 2; c++) same &= out[size_t(i) * 2 + c] == int16_t(std::lrint(in[size_t(i - Limiter::LOOKAHEAD) * 2 + c]));
  check(same, "quiet sound comes out unchanged, LOOKAHEAD frames later");

  int peak = 0, at_top = 0;                            /* the burst: under the ceiling, never cut flat */
  for (size_t i = 0; i < out.size(); i++)
  {
    peak = std::max(peak, std::abs(int(out[i])));
    at_top += std::abs(int(out[i])) >= 32767;
  }
  check(peak <= int(Limiter::CEILING * 1.01f), "the loudest sample stays at the ceiling");
  check(at_top == 0, "no sample cut at full scale");
  check(lim.limited > 0, "the burst was limited");

  float late = 0;                                      /* 0.5 s after the burst: full gain again */
  for (int i = N * 9 / 10; i < N; i++) late = std::max(late, std::fabs(float(out[size_t(i) * 2])));
  check(late > 19000.f, "the gain comes back after the burst");

  if (failures) return 1;
  printf("limiter: all passed (peak %d of 32767)\n", peak);
  return 0;
}
