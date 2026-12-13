// SPDX-License-Identifier: MIT
#include "voice_agent/micro_wake.hpp"

#include <cstdio>
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "frontend.h"
#include "frontend_util.h"
#include "tensorflow/lite/micro/micro_allocator.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/micro/micro_resource_variable.h"
#include "tensorflow/lite/micro/schema/schema_generated.h"

namespace beachref::voice {

namespace {

constexpr const char* kTag = "mww";
constexpr int kFeatures = 40;           // spectrogram channels per slice
constexpr std::size_t kVarArena = 1024;  // the streaming models' state variables
constexpr int kSampleRate = 16000;

using Resolver = tflite::MicroMutableOpResolver<20>;

/// The operations microWakeWord's streaming models use.
bool add_ops(Resolver* r) {
  return r->AddCallOnce() == kTfLiteOk && r->AddVarHandle() == kTfLiteOk && r->AddReshape() == kTfLiteOk &&
         r->AddReadVariable() == kTfLiteOk && r->AddStridedSlice() == kTfLiteOk &&
         r->AddConcatenation() == kTfLiteOk && r->AddAssignVariable() == kTfLiteOk && r->AddConv2D() == kTfLiteOk &&
         r->AddMul() == kTfLiteOk && r->AddAdd() == kTfLiteOk && r->AddMean() == kTfLiteOk &&
         r->AddFullyConnected() == kTfLiteOk && r->AddLogistic() == kTfLiteOk && r->AddQuantize() == kTfLiteOk &&
         r->AddDepthwiseConv2D() == kTfLiteOk && r->AddAveragePool2D() == kTfLiteOk &&
         r->AddMaxPool2D() == kTfLiteOk && r->AddPad() == kTfLiteOk && r->AddPack() == kTfLiteOk &&
         r->AddSplitV() == kTfLiteOk;
}

uint8_t* psram(std::size_t n) {
  return static_cast<uint8_t*>(heap_caps_aligned_alloc(16, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}

struct Loaded {
  std::string name;
  WakeDetector detector;
  uint8_t* var_arena = nullptr;
  uint8_t* arena = nullptr;
  std::unique_ptr<tflite::MicroInterpreter> interpreter;
  int stride = 1;  // feature slices per inference
  int step = 0;

  Loaded() = default;
  Loaded(const Loaded&) = delete;
  Loaded& operator=(const Loaded&) = delete;
  /// Frees the arenas on every path, also a failed load().
  ~Loaded() {
    interpreter.reset();  // uses the arenas
    heap_caps_free(arena);
    heap_caps_free(var_arena);
  }
};

}  // namespace

struct MicroWake::Impl {
  Resolver resolver;
  FrontendState frontend{};
  bool frontend_ok = false;
  std::vector<std::unique_ptr<Loaded>> models;
  int8_t features[kFeatures] = {};
  int64_t infer_us = 0;
  uint32_t infers = 0;

  ~Impl() {
    models.clear();
    if (frontend_ok) FrontendFreeStateContents(&frontend);
  }

  bool load(const Model& spec) {
    const tflite::Model* model = tflite::GetModel(spec.tflite);
    if (model->version() != TFLITE_SCHEMA_VERSION) {
      ESP_LOGE(kTag, "%s: unsupported model schema", spec.name.c_str());
      return false;
    }
    auto m = std::make_unique<Loaded>();
    m->name = spec.name;
    m->detector = WakeDetector(spec.settings);
    m->var_arena = psram(kVarArena);
    if (!m->var_arena) return false;
    // The manifest's arena size depends on the TFLM / esp-nn version: try it,
    // then 1.5x and 2x.
    for (std::size_t size : {spec.arena_size, spec.arena_size * 3 / 2, spec.arena_size * 2}) {
      size = (size + 15) & ~std::size_t{15};
      m->arena = psram(size);
      if (!m->arena) return false;
      tflite::MicroAllocator* va = tflite::MicroAllocator::Create(m->var_arena, kVarArena);
      tflite::MicroResourceVariables* vars = tflite::MicroResourceVariables::Create(va, 20);
      m->interpreter = std::make_unique<tflite::MicroInterpreter>(model, resolver, m->arena, size, vars);
      if (m->interpreter->AllocateTensors() == kTfLiteOk) {
        ESP_LOGI(kTag, "%s: arena %u of %u bytes", spec.name.c_str(),
                 static_cast<unsigned>(m->interpreter->arena_used_bytes()), static_cast<unsigned>(size));
        break;
      }
      m->interpreter.reset();
      heap_caps_free(m->arena);
      m->arena = nullptr;
    }
    if (!m->interpreter) {
      ESP_LOGE(kTag, "%s: tensors do not fit", spec.name.c_str());
      return false;
    }
    const TfLiteTensor* in = m->interpreter->input(0);
    const TfLiteTensor* out = m->interpreter->output(0);
    if (in->dims->size != 3 || in->dims->data[0] != 1 || in->dims->data[2] != kFeatures || in->type != kTfLiteInt8 ||
        out->dims->size != 2 || out->dims->data[1] != 1 || out->type != kTfLiteUInt8) {
      ESP_LOGE(kTag, "%s: not a microWakeWord streaming model", spec.name.c_str());
      return false;
    }
    m->stride = in->dims->data[1];
    models.push_back(std::move(m));
    return true;
  }

  /// One feature slice into every model; the name of a detected wake word.
  const char* infer() {
    const char* heard = nullptr;
    for (auto& m : models) {
      TfLiteTensor* in = m->interpreter->input(0);
      std::memcpy(in->data.int8 + kFeatures * m->step, features, kFeatures);
      if (++m->step < m->stride) continue;
      m->step = 0;
      const int64_t t0 = esp_timer_get_time();
      if (m->interpreter->Invoke() != kTfLiteOk) continue;
      infer_us += esp_timer_get_time() - t0;
      ++infers;
      if (m->detector.push(m->interpreter->output(0)->data.uint8[0]) && !heard) heard = m->name.c_str();
    }
    return heard;
  }
};

MicroWake::MicroWake() : impl_(std::make_unique<Impl>()) {}
MicroWake::~MicroWake() = default;

bool MicroWake::begin(const std::vector<Model>& models) {
  if (!add_ops(&impl_->resolver)) {
    ESP_LOGE(kTag, "cannot register the model operations");
    return false;
  }
  // The frontend settings all microWakeWord models were trained with.
  FrontendConfig c{};
  FrontendFillConfigWithDefaults(&c);
  c.window.size_ms = 30;
  c.window.step_size_ms = 10;
  c.filterbank.num_channels = kFeatures;
  c.filterbank.lower_band_limit = 125.0f;
  c.filterbank.upper_band_limit = 7500.0f;
  c.noise_reduction.smoothing_bits = 10;
  c.noise_reduction.even_smoothing = 0.025f;
  c.noise_reduction.odd_smoothing = 0.06f;
  c.noise_reduction.min_signal_remaining = 0.05f;
  c.pcan_gain_control.enable_pcan = 1;
  c.pcan_gain_control.strength = 0.95f;
  c.pcan_gain_control.offset = 80.0f;
  c.pcan_gain_control.gain_bits = 21;
  c.log_scale.enable_log = 1;
  c.log_scale.scale_shift = 6;
  if (!FrontendPopulateState(&c, &impl_->frontend, kSampleRate)) {
    ESP_LOGE(kTag, "speech frontend failed");
    return false;
  }
  impl_->frontend_ok = true;
  for (const Model& m : models) impl_->load(m);
  return !impl_->models.empty();
}

const char* MicroWake::feed(const int16_t* pcm, std::size_t samples) {
  const char* heard = nullptr;
  while (samples > 0) {
    std::size_t read = 0;
    const FrontendOutput out = FrontendProcessSamples(&impl_->frontend, pcm, samples, &read);
    if (read == 0) break;
    pcm += read;
    samples -= read;
    if (out.size != static_cast<std::size_t>(kFeatures)) continue;
    for (int i = 0; i < kFeatures; ++i) impl_->features[i] = wake_feature_to_int8(out.values[i]);
    if (const char* h = impl_->infer(); h && !heard) heard = h;
  }
  return heard;
}

void MicroWake::reset() {
  for (auto& m : impl_->models) m->detector.reset();
}

std::string MicroWake::take_peaks(uint8_t* max) {
  std::string s;
  char buf[48];
  *max = 0;
  for (auto& m : impl_->models) {
    const uint8_t p = m->detector.take_peak();
    if (p > *max) *max = p;
    std::snprintf(buf, sizeof buf, "%s%s %.2f", s.empty() ? "" : ", ", m->name.c_str(),
                  static_cast<double>(p) / 255.0);
    s += buf;
  }
  return s;
}

uint32_t MicroWake::take_inference_us() {
  const uint32_t avg = impl_->infers ? static_cast<uint32_t>(impl_->infer_us / impl_->infers) : 0;
  impl_->infer_us = 0;
  impl_->infers = 0;
  return avg;
}

}  // namespace beachref::voice
