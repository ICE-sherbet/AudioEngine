#pragma once
#include <memory>
#include <string_view>

#include "AudioTypes.h"

namespace base {

class AudioSystem {
 public:
  static std::unique_ptr<AudioSystem> Create(const audio::InitDesc& = {});
  ~AudioSystem();

  AudioSystem(const AudioSystem&) = delete;
  AudioSystem& operator=(const AudioSystem&) = delete;

	audio::SoundHandle CreateSoundFromWavFile(std::string_view path);
  void DestroySound(audio::SoundHandle);

  audio::ChannelHandle PlayOneShot(audio::SoundHandle, float volume = 1.0f,
                            bool loop = false);
  void Stop(audio::ChannelHandle, bool immediate = true);
  void SetVolume(audio::ChannelHandle, float volume);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
  AudioSystem();
};

}  // namespace base
