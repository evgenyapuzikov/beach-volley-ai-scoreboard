// SPDX-License-Identifier: MIT
//
// Small PCM helpers shared by the board's audio path and the host tools:
// WAV files (the admin page's mic recording, clips for the cloud model),
// synthesized test sounds, and signal levels. 16-bit signed samples,
// interleaved when there is more than one channel.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace beachref::voice {

/// A complete RIFF/WAVE file (PCM, 16 bit, little endian) holding `count`
/// interleaved samples (count = frames x channels).
std::string wav_file(const int16_t* samples, std::size_t count, uint32_t sample_rate, uint16_t channels);

/// A referee's pea whistle, mono: a ~3 kHz tone rattled ~30 times a second by
/// the pea, `ms` long with soft edges. `peak` is the loudest sample (0..32767).
std::vector<int16_t> referee_whistle(uint32_t sample_rate, uint32_t ms = 700, int16_t peak = 32000);

/// A plain sine tone, mono, with 10 ms fades (speaker check).
std::vector<int16_t> sine_tone(uint32_t sample_rate, double hz, uint32_t ms, int16_t peak = 30000);

/// Mono to interleaved stereo (both channels the same).
std::vector<int16_t> mono_to_stereo(const std::vector<int16_t>& mono);

struct ChannelLevel {
  int peak = 0;     // largest |sample|
  double rms = 0;   // root mean square
};

/// Peak and RMS per channel of interleaved samples (count = frames x channels).
std::vector<ChannelLevel> channel_levels(const int16_t* samples, std::size_t count, uint16_t channels);

/// 16-bit samples and the sample rate from a PCM WAV file (the first channel
/// when it has more). False if it is not a 16-bit PCM WAV.
bool parse_wav(const std::string& wav, std::vector<int16_t>* mono, uint32_t* sample_rate);

/// Changes the sample rate (linear interpolation after a light low-pass when
/// going down, e.g. 24 kHz TTS speech to the board's 16 kHz).
std::vector<int16_t> resample(const int16_t* in, std::size_t count, uint32_t from_rate, uint32_t to_rate);

}  // namespace beachref::voice
