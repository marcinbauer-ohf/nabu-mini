// Walkie clip: a valid 16 kHz mono WAV header, normalising lifts a quiet clip without clipping a loud one, and the
// press / release sounds stay in range.
// c++ -std=c++17 -I. test/walkie_test.cpp -o /tmp/walkie_test && /tmp/walkie_test
#include <cassert>
#include <cstdio>
#include "walkie.h"
using namespace walkie;
static uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t) p[3] << 24; }
int main() {
  uint8_t h[HEADER];
  wav_header(h, 16000);
  assert(!memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVEfmt ", 8) && !memcmp(h + 36, "data", 4));
  assert(u32(h + 4) == 36 + 32000 && u32(h + 16) == 16 && u32(h + 24) == 16000 && u32(h + 28) == 32000);
  assert(h[20] == 1 && h[22] == 1 && h[32] == 2 && h[34] == 16 && u32(h + 40) == 32000);
  int16_t quiet[] = {100, -1000, 500}, loud[] = {32767, -32768, 0}, silent[] = {0, 1, -1};
  assert(normalise(quiet, 3) == MAX_GAIN && quiet[1] == -8000);  // capped at MAX_GAIN
  normalise(loud, 3);
  assert(loud[0] <= 0.71f * 32767 && loud[1] >= -0.71f * 32768);  // down to PEAK, never past
  normalise(silent, 3);
  assert(silent[1] == 8);  // silence stays near silence
  // Sounds: the lengths they're built from, never past AMP, and they end quiet (no click when the speaker stops).
  for (auto v : {press_sound(), release_sound()}) {
    for (int16_t x : v) assert(std::abs(x) <= AMP);
    for (size_t i = v.size() - 4; i < v.size(); i++) assert(std::abs(v[i]) < AMP / 10);
  }
  assert(press_sound().size() == RATE / 1000 * (60 + 20 + 50 + 15 + 70));
  assert(release_sound().size() == RATE / 1000 * (60 + 15 + 80 + 20 + 160));
  puts("walkie ok");
}
