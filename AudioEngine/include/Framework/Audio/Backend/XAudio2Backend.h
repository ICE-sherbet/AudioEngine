#pragma once
#include <xaudio2.h>

#include <atomic>
#include <memory>
#include <unordered_map>
#include <vector>

#include "Audio/IAudioBackend.h"

#pragma comment(lib, "xaudio2.lib")

namespace base::audio {

  struct FormatKey {
  uint32_t sampleRate{};
  uint16_t channels{};
  uint16_t bits{};
  uint8_t isFloat{};
  uint8_t _pad{};
  uint32_t channelMask{};
  bool operator==(const FormatKey& o) const noexcept {
    return sampleRate == o.sampleRate && channels == o.channels &&
           bits == o.bits && isFloat == o.isFloat &&
           channelMask == o.channelMask;
  }
};
struct FormatKeyHash {
  size_t operator()(const FormatKey& k) const noexcept {
    size_t h = std::hash<uint64_t>{}(((uint64_t)k.sampleRate << 32) ^
                                     (uint64_t)k.channelMask);
    h ^= (std::hash<uint32_t>{}(((uint32_t)k.channels << 16) | k.bits) +
          (k.isFloat ? 0x9e3779b9u : 0u));
    return h;
  }
};

class XAudio2Backend final : public IAudioBackend {
 public:
  XAudio2Backend() = default;
  ~XAudio2Backend() override { Shutdown(); }

  bool Init(const AudioEngineDesc& desc) override;
  void Shutdown() override;

  SoundHandle CreateSound(const BackendSound& in_sound) override;
  void DestroySound(SoundHandle sid) override;

  bool Play(ChannelHandle cid, SoundHandle sid, float volume, bool loop) override;
  void Stop(ChannelHandle cid, bool immediate) override;
  void SetVolume(ChannelHandle cid, float volume) override;

  void ReclaimFinishedChannels() override;
  void SetWakeHandler(WakeFn fn, void* user) override;

 private:
  struct Voice {
    IXAudio2SourceVoice* xvoice = nullptr;
    std::atomic<bool> in_use{false};
    std::atomic<bool> finished{false};
    uint16_t channels = 0;
    ChannelHandle cid = 0;

    Voice() noexcept = default;
    Voice(const Voice&) = delete;
    Voice& operator=(const Voice&) = delete;
    Voice(Voice&&) = delete;
    Voice& operator=(Voice&&) = delete;
  };

  struct VoiceCallback : IXAudio2VoiceCallback {
    audio::WakeFn wakeFn = nullptr;
    void* wakeUser = nullptr;

    void __stdcall OnBufferEnd(void* ctx) override {
      if (wakeFn) wakeFn(wakeUser);
    }
    void __stdcall OnStreamEnd() override {
      if (wakeFn) wakeFn(wakeUser);
    }
    void __stdcall OnVoiceError(void*, HRESULT) override {
      if (wakeFn) wakeFn(wakeUser);
    }
    void __stdcall OnVoiceProcessingPassStart(UINT32) override {}
    void __stdcall OnVoiceProcessingPassEnd() override {}
    void __stdcall OnBufferStart(void*) override {}
    void __stdcall OnLoopEnd(void*) override {}
  };

  struct VoicePool {
    WAVEFORMATEX wfx{};
    WAVEFORMATEXTENSIBLE wfxe{};
    bool useExt = false;
    std::unique_ptr<Voice[]> voices;
    size_t count = 0;

    VoicePool() = default;
    VoicePool(const VoicePool&) = delete;
    VoicePool& operator=(const VoicePool&) = delete;
    VoicePool(VoicePool&&) = default;
    VoicePool& operator=(VoicePool&&) = default;
  };

  struct SoundInt {
    WAVEFORMATEX srcWfx{};
    std::vector<uint8_t> srcData;
    uint16_t channels = 0;
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;

    const uint8_t* pData = nullptr;
    uint32_t dataBytes = 0;
    std::vector<uint8_t> converted;

    FormatKey key{};
  };

  bool EnsurePool(const FormatKey& key, size_t count_hint, VoicePool** out);
  static Voice* TryAllocFrom(VoicePool& pool);
  Voice* FindActive(ChannelHandle cid);

  IXAudio2* xaudio_ = nullptr;
  IXAudio2MasteringVoice* master_ = nullptr;
  VoiceCallback cb_{};
  AudioEngineDesc cfg_{};

  std::unordered_map<FormatKey, VoicePool, FormatKeyHash> pools_;
  std::vector<SoundInt> sounds_;
  std::unordered_map<ChannelHandle, Voice*> active_;
  WakeFn wakeFn_ = nullptr;
  void* wakeUser_ = nullptr;
};

}  // namespace base::audio
