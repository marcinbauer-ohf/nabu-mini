#pragma once
// Walkie-talkie (README, Buttons): BOOT held records the mic into PSRAM; on release the clip is served as
// http://<device>/walkie.wav and the esphome.nabu_mini_walkie event tells HA to play it on another speaker.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace walkie {
constexpr uint32_t RATE = 16000;                        // the mic's rate (ES8311 runs everything at 16 kHz)
constexpr size_t HEADER = 44, MAX_SAMPLES = RATE * 30;  // 30 s at most: 960 KB of PSRAM
// Tuning knobs. The raw mic is quiet (Assist adds its own gain in HA), so each clip is scaled until its loudest
// sample reaches PEAK of full scale, by MAX_GAIN at most so a silent clip doesn't become loud hiss. HOLD_MS: a
// shorter press is a click (short or double press) and starts nothing; MIN_MS: a shorter recording is thrown away.
constexpr float PEAK = 0.7f, MAX_GAIN = 8.0f;
constexpr uint32_t HOLD_MS = 250, MIN_MS = 300;

// Walkie sounds, made here at RATE and played straight to the speaker (walkie_sound in the YAML). Press: a burst of
// squelch, then a rising two-tone chirp (talk permit). Release: a falling roger beep, then the squelch tail.
// Tuning knobs: AMP (of 32767, before the volume), the tones and lengths in press_sound / release_sound.
constexpr float AMP = 9000;
inline void tone(std::vector<int16_t> &v, float hz, int ms) {
  int n = RATE / 1000 * ms, fade = RATE / 1000 * 3;  // 3 ms in and out, so it doesn't click
  for (int i = 0; i < n; i++)
    v.push_back((int16_t) (AMP * std::min({1.0f, (float) i / fade, (float) (n - i) / fade}) * sinf(6.2831853f * hz * i / RATE)));
}
inline void squelch(std::vector<int16_t> &v, int ms) {  // radio hiss fading out
  int n = RATE / 1000 * ms;
  uint32_t seed = 12345;
  float lp = 0;
  for (int i = 0; i < n; i++) {
    seed = seed * 1664525 + 1013904223;
    lp += 0.5f * ((int32_t) seed / 2147483648.0f - lp);  // a little low-passed, less harsh
    v.push_back((int16_t) (AMP * 0.8f * lp * (n - i) / n));
  }
}
inline void gap(std::vector<int16_t> &v, int ms) { v.insert(v.end(), RATE / 1000 * ms, 0); }
inline std::vector<int16_t> press_sound() {
  std::vector<int16_t> v;
  squelch(v, 60); gap(v, 20); tone(v, 1400, 50); gap(v, 15); tone(v, 2100, 70);
  return v;
}
inline std::vector<int16_t> release_sound() {
  std::vector<int16_t> v;
  tone(v, 2100, 60); gap(v, 15); tone(v, 1400, 80); gap(v, 20); squelch(v, 160);
  return v;
}

// RIFF/WAVE header for n 16-bit mono samples at RATE.
inline void wav_header(uint8_t *h, uint32_t n) {
  auto u32 = [h](int at, uint32_t v) { for (int i = 0; i < 4; i++) h[at + i] = v >> (8 * i); };
  auto u16 = [h](int at, uint16_t v) { h[at] = v; h[at + 1] = v >> 8; };
  memcpy(h, "RIFF", 4); u32(4, 36 + n * 2); memcpy(h + 8, "WAVEfmt ", 8);
  u32(16, 16); u16(20, 1); u16(22, 1); u32(24, RATE); u32(28, RATE * 2); u16(32, 2); u16(34, 16);
  memcpy(h + 36, "data", 4); u32(40, n * 2);
}

// Loudest sample to PEAK (never past it, so it can't clip), gain capped at MAX_GAIN.
inline float normalise(int16_t *s, size_t n) {
  int peak = 1;
  for (size_t i = 0; i < n; i++) peak = std::max(peak, std::abs((int) s[i]));
  float g = std::min(MAX_GAIN, PEAK * 32767 / peak);
  for (size_t i = 0; i < n; i++) s[i] = (int16_t) (s[i] * g);
  return g;
}

inline uint8_t *buf = nullptr;      // HEADER bytes, then the samples
inline std::atomic<size_t> len{0};  // samples recorded (written by the mic task)
inline std::atomic<bool> rec{false};
inline size_t clip = 0;             // samples in the clip being served; 0 while recording or after a too-short one
inline std::vector<int16_t> sound;  // the walkie sound being played, and how far
inline size_t sound_at = 0;
inline uint32_t start_ms = 0, sent_ms = 0;
inline bool recording() { return rec; }
}  // namespace walkie

#ifdef USE_ESP32
#include <esp_heap_caps.h>
#include "esphome/components/microphone/microphone_source.h"
#include "esphome/components/network/util.h"
#include "esphome/components/web_server_base/web_server_base.h"

namespace walkie {
inline esphome::microphone::MicrophoneSource *src = nullptr;

struct Handler : AsyncWebHandler {
  bool canHandle(AsyncWebServerRequest *r) const override {
    char b[AsyncWebServerRequest::URL_BUF_SIZE];
    return r->url_to(b) == "/walkie.wav";
  }
  // ponytail: one buffer, so a new recording overwrites a clip HA is still fetching; double-buffer if that bites.
  void handleRequest(AsyncWebServerRequest *r) override {
    if (clip == 0) return r->send(404);
    r->send(r->beginResponse(200, "audio/wav", buf, HEADER + clip * 2));
  }
};

// on_boot, after Wi-Fi's setup: the buffer, our own mic source (non-passive: the wake word is off while asleep on
// battery), and the web server (web_server_base alone never starts it; web_server would, with its whole UI).
inline void setup(esphome::microphone::Microphone *mic) {
  buf = (uint8_t *) heap_caps_malloc(HEADER + MAX_SAMPLES * 2, MALLOC_CAP_SPIRAM);
  src = new esphome::microphone::MicrophoneSource(mic, 16, 1, false);
  src->add_channel(0);
  src->add_data_callback([](const std::vector<uint8_t> &d) {
    if (!rec) return;
    size_t at = len, n = std::min(d.size() / 2, MAX_SAMPLES - at);
    memcpy(buf + HEADER + at * 2, d.data(), n * 2);
    len = at + n;
  });
  auto *ws = esphome::web_server_base::global_web_server_base;
  ws->add_handler(new Handler());
  ws->init();
}

inline bool start() {
  if (buf == nullptr || rec) return false;
  clip = 0;
  len = 0;
  start_ms = esphome::millis();
  rec = true;
  src->start();
  return true;
}

// Ends the recording. Returns the clip's URL, or "" when there's nothing to send: too short (clip stays 0) or no IP.
inline std::string stop() {
  if (!rec) return "";
  rec = false;
  src->stop();
  if (esphome::millis() - start_ms < MIN_MS) return "";
  size_t n = len;
  float g = normalise((int16_t *) (buf + HEADER), n);
  wav_header(buf, n);
  clip = n;
  sent_ms = esphome::millis();
  ESP_LOGI("walkie", "%.1f s recorded, gain x%.1f", n / (float) RATE, g);
  for (auto &ip : esphome::network::get_ip_addresses()) {
    if (!ip.is_set() || !ip.is_ip4()) continue;
    char b[esphome::network::IP_ADDRESS_BUFFER_SIZE];
    return "http://" + std::string(ip.str_to(b)) + "/walkie.wav?t=" + std::to_string(sent_ms);  // new URL per clip
  }
  return "";
}
}  // namespace walkie
#endif
