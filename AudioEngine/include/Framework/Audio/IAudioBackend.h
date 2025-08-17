#pragma once

#include "AudioTypes.h"

namespace base::audio {

struct AudioEngineDesc {
  uint32_t pool_mono = 32;
  uint32_t pool_stereo = 32;
};
struct BackendSound {
  WAVEFORMATEX wfx{};
  std::vector<uint8_t> pcm;
  uint16_t channels = 0;
  uint32_t sample_rate = 0;
};

using WakeFn = void(*)(void*) noexcept;
class IAudioBackend {
 public:
  virtual ~IAudioBackend() = default;
  virtual bool Init(const AudioEngineDesc& desc) = 0;
  virtual void Shutdown() = 0;

  virtual SoundHandle CreateSound(const BackendSound& in_sound) = 0;
  virtual void DestroySound(SoundHandle sid) = 0;

  virtual bool Play(ChannelHandle vid, SoundHandle sid, float volume, bool loop) = 0;
  virtual void Stop(ChannelHandle vid, bool immediate) = 0;
  virtual void SetVolume(ChannelHandle vid, float v) = 0;

  virtual void ReclaimFinishedChannels() = 0;
  virtual void SetWakeHandler(WakeFn fn, void* user) = 0;
};

}  // namespace base::audio
