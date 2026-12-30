// SPDX-License-Identifier: MIT
#include "voice_core/loudness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace beachref::voice {

namespace {

// The numbers of pack_clips.py.
constexpr float kRate = 16000.0f;
constexpr float kPeak = 30000.0f;
constexpr float kTargetDb = -10.0f;
constexpr float kMaxDriveDb = 14.0f;
constexpr float kLowCutHz = 250.0f;
constexpr float kPresenceHz = 1500.0f;
constexpr float kPresenceDb = 4.0f;
constexpr std::size_t kLookahead = 32;  // 2 ms
constexpr float kRecover = 1.0f / 800;  // per sample: 50 ms release
constexpr std::size_t kFade = 80;       // 5 ms
constexpr std::size_t kFrame = 320;     // 20 ms
constexpr int kMaxPasses = 12;
constexpr std::size_t kMeasure = 80000;  // the first 5 s set the drive (longer than every clip)
constexpr float kSilence = 100.0f;  // a peak below this (-50 dBFS) is no speech
constexpr float kTwoPi = 6.28318530718f;

float db_gain(float db) { return std::pow(10.0f, db / 20.0f); }

/// Second-order filter (Audio EQ Cookbook).
class Biquad {
 public:
  Biquad(float b0, float b1, float b2, float a0, float a1, float a2)
      : b0_(b0 / a0), b1_(b1 / a0), b2_(b2 / a0), a1_(a1 / a0), a2_(a2 / a0) {}
  float operator()(float x) {
    const float y = b0_ * x + b1_ * x1_ + b2_ * x2_ - a1_ * y1_ - a2_ * y2_;
    x2_ = x1_;
    x1_ = x;
    y2_ = y1_;
    y1_ = y;
    return y;
  }

 private:
  float b0_, b1_, b2_, a1_, a2_;
  float x1_ = 0, x2_ = 0, y1_ = 0, y2_ = 0;
};

Biquad low_cut() {
  const float w = kTwoPi * kLowCutHz / kRate;
  const float c = std::cos(w), alpha = std::sin(w) / std::sqrt(2.0f);
  return {(1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + alpha, -2 * c, 1 - alpha};
}

Biquad presence() {
  const float w = kTwoPi * kPresenceHz / kRate;
  const float c = std::cos(w), g = std::pow(10.0f, kPresenceDb / 40.0f);
  const float k = 2 * std::sqrt(g) * std::sin(w) / std::sqrt(2.0f);
  return {g * (g + 1 + (g - 1) * c + k), -2 * g * (g - 1 + (g + 1) * c), g * (g + 1 + (g - 1) * c - k),
          g + 1 - (g - 1) * c + k,       2 * (g - 1 - (g + 1) * c),      g + 1 - (g - 1) * c - k};
}

/// Rounded and held at kPeak (inline: std::lround is a library call).
int16_t to_sample(float v) {
  v = std::clamp(v, -kPeak, kPeak);
  return static_cast<int16_t>(static_cast<int>(v < 0 ? v - 0.5f : v + 0.5f));
}

/// Mean power per frame, then the level of the frames with speech.
class LevelMeter {
 public:
  explicit LevelMeter(std::size_t samples) { power_.reserve(samples / kFrame + 1); }
  void add(float v) {
    sum_ += v * v;
    if (++n_ == kFrame) flush();
  }
  float db() {
    if (power_.empty()) flush();  // shorter than one frame
    const float top = *std::max_element(power_.begin(), power_.end());
    float sum = 0;
    int n = 0;
    for (float p : power_)
      if (p >= top / 100) {
        sum += p;
        ++n;
      }
    return 10 * std::log10(std::max(sum / static_cast<float>(n), 1.0f) / (32768.0f * 32768.0f));
  }

 private:
  void flush() {
    power_.push_back(sum_ / static_cast<float>(kFrame));
    sum_ = 0;
    n_ = 0;
  }
  std::vector<float> power_;
  float sum_ = 0;
  std::size_t n_ = 0;
};

/// Calls out(i, sample) with x * gain for the first n samples, peaks held at
/// kPeak. The gain a sample needs is held from kLookahead samples before it
/// (sliding maximum of the level), recovers by kRecover and is averaged over
/// the same window: it never jumps and no peak passes. out may overwrite x[i]:
/// that sample is not read again. Runs several times per reply on the board,
/// where a float division is a library call: only a new maximum divides.
template <typename Out>
void limit(const std::vector<int16_t>& x, std::size_t n, float gain, Out out) {
  struct Over {
    std::size_t at;
    float level;
  };
  std::array<Over, kLookahead> window{};  // levels over kPeak, decreasing, oldest first (ring)
  std::size_t head = 0, count = 0;
  std::array<float, kLookahead> held{};  // the last kLookahead gains (ring)
  float env = 1.0f, total = 0.0f;
  float top = 0.0f, need = 1.0f;  // window[head].level and the gain it needs
  const float mean_gain = gain / static_cast<float>(kLookahead);
  for (std::size_t i = 0; i < n + kLookahead - 1; ++i) {
    if (count && window[head].at + kLookahead <= i) {
      head = (head + 1) % kLookahead;
      --count;
    }
    if (i < n) {
      const float v = std::fabs(static_cast<float>(x[i])) * gain;
      if (v > kPeak) {
        while (count && window[(head + count - 1) % kLookahead].level <= v) --count;
        window[(head + count) % kLookahead] = {i, v};
        ++count;
      }
    }
    const float now = count ? window[head].level : 0.0f;
    if (now != top) {
      top = now;
      need = count ? kPeak / now : 1.0f;
    }
    env = std::min(need, env + (1.0f - env) * kRecover);
    const std::size_t slot = i % kLookahead;
    total += env - held[slot];
    held[slot] = env;
    if (slot + 1 == kLookahead) {  // a fresh sum now and then: no rounding drift
      total = 0;
      for (float h : held) total += h;
    }
    if (i + 1 < kLookahead) continue;
    const std::size_t at = i + 1 - kLookahead;
    out(at, static_cast<float>(x[at]) * mean_gain * total);
  }
}

}  // namespace

float speech_level_db(const std::vector<int16_t>& pcm16k) {
  LevelMeter m(pcm16k.size());
  for (int16_t v : pcm16k) m.add(static_cast<float>(v));
  return m.db();
}

void make_loud(std::vector<int16_t>* pcm16k) {
  std::vector<int16_t>& x = *pcm16k;
  float peak = 0;
  for (int16_t v : x) peak = std::max(peak, std::fabs(static_cast<float>(v)));
  if (peak < kSilence) return;

  // Filter twice: first only for the new peak, then stored at full level.
  peak = 1;
  {
    Biquad low = low_cut(), high = presence();
    for (int16_t v : x) peak = std::max(peak, std::fabs(high(low(static_cast<float>(v)))));
  }
  {
    Biquad low = low_cut(), high = presence();
    const float g = kPeak / peak;
    for (int16_t& v : x)
      v = to_sample(high(low(static_cast<float>(v))) * g);
  }

  // Limiting takes some level away: approach the target.
  float drive = 0;
  const std::size_t measured = std::min(x.size(), kMeasure);
  for (int pass = 0; pass < kMaxPasses && drive < kMaxDriveDb; ++pass) {
    LevelMeter m(measured);
    limit(x, measured, db_gain(drive), [&m](std::size_t, float v) { m.add(v); });
    const float step = kTargetDb - m.db();
    if (step < 0.2f) break;
    drive = std::min(kMaxDriveDb, drive + 1.5f * step);
  }
  const std::size_t n = x.size();
  limit(x, n, db_gain(drive), [&x, n](std::size_t i, float v) {
    const std::size_t edge = std::min(i + 1, n - i);
    if (edge < kFade) v *= static_cast<float>(edge) / static_cast<float>(kFade);
    x[i] = to_sample(v);
  });
}

}  // namespace beachref::voice
