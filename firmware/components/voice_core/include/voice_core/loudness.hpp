// SPDX-License-Identifier: MIT
//
// Makes speech loud for a small speaker outdoors: the same processing as the
// clips get at build time (voice_agent/tools/pack_clips.py), for speech that
// arrives while the board runs (the AI referee's replies). Keep both in step:
// ClipPack.MakeLoudMatchesPackScript compares them.
#pragma once

#include <cstdint>
#include <vector>

namespace beachref::voice {

/// Speech level: RMS in dBFS of the 20 ms frames within 20 dB of the loudest
/// one (16 kHz mono).
float speech_level_db(const std::vector<int16_t>& pcm16k);

/// Low cut, a little presence and a look-ahead limiter towards -10 dBFS
/// speech level, peak at most 30000, 5 ms fades. Works in place (16 kHz mono);
/// silence stays as it is.
void make_loud(std::vector<int16_t>* pcm16k);

}  // namespace beachref::voice
