#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmreg.h>
#include <objbase.h>
#include <ks.h>
#include <ksmedia.h>
#include <string>

#include <cstdint>
#include <cmath>
#include <vector>

namespace base::audio {
using SoundHandle = uint32_t;
using ChannelHandle = uint32_t;
inline constexpr ChannelHandle kInvalidChannel = 0;

struct InitDesc {
  uint32_t command_queue_capacity_pow2 = 1u << 12;
  uint32_t pool_mono = 32;
  uint32_t pool_stereo = 32;
};
enum class SampleFormat : uint8_t {
  PCM_U8,
  PCM_S16,
  PCM_S24,
  PCM_S32,
  FLOAT32,
  FLOAT64,
  MS_ADPCM,
  UNKNOWN
};

struct AudioFormat {
  uint32_t sample_rate = 0;
  uint16_t channels = 0;
  SampleFormat sample_format = SampleFormat::UNKNOWN;

  uint16_t bits_per_sample = 0;
  uint16_t valid_bits_per_sample = 0;
  uint32_t channel_mask = 0;
  uint32_t block_align = 0;
  uint32_t avg_bytes_per_sec = 0;
};

struct WavData {
  AudioFormat fmt;
  std::vector<uint8_t> data;
  uint16_t adpcm_samples_per_block = 0;
};

class CoInitGuard {
 public:
  explicit CoInitGuard(DWORD model = COINIT_MULTITHREADED) noexcept {
    hr_ = CoInitializeEx(nullptr, model);
    if (hr_ == RPC_E_CHANGED_MODE) changedMode_ = true;
  }

  ~CoInitGuard() {
    if (hr_ == S_OK) CoUninitialize();
  }

  bool ok() const noexcept {
    return hr_ == S_OK || hr_ == S_FALSE || hr_ == RPC_E_CHANGED_MODE;
  }

 private:
  HRESULT hr_{E_FAIL};
  bool changedMode_{false};
};


struct Vec3 {
  float x{}, y{}, z{};
};
inline Vec3 Sub(const Vec3& a, const Vec3& b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}
inline float Dot(const Vec3& a, const Vec3& b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline float Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }
inline Vec3 Normalize(const Vec3& v) {
  float l = Length(v);
  return (l > 1e-6f) ? Vec3{v.x / l, v.y / l, v.z / l} : Vec3{0, 0, 1};
}
inline float Clamp(float v, float lo, float hi) {
  return std::max<float>(lo, std::min<float>(v, hi));
}
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }

struct ListenerState {
  Vec3 pos{0, 0, 0};
  Vec3 forward{0, 0, 1};
  Vec3 up{0, 1, 0};
};

struct SourceState {
  Vec3 pos{0, 0, 0};
  float ref_distance_m{1.0f};
  float max_distance_m{30.0f};
  float rolloff{1.0f};
  int zone_id{0};      // ReverbModel に渡す任意ID
  int material_id{0};  // Occlusion 側で使いたければ利用
};

struct SpatialMixParams {
  std::vector<float> ch_gains;  // スピーカ数に合わせて可変
  float dry_gain{1.0f};
  float lpf_cutoff_hz{20000.0f};
  float reverb_send{0.0f};
};

struct AcousticsEnvironment {
  float base_cutoff_hz{20000.0f};
  float min_gain{0.01f};
  float update_rate_hz{60.0f};
  float smooth_time_ms{30.0f};
};

}  // namespace base
