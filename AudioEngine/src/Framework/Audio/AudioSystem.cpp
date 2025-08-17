#include "Audio/AudioSystem.h"

#include <atomic>
#include <chrono>
#include <thread>

#include "Audio/Backend/XAudio2Backend.h"
#include "Audio/Commands.h"
#include "Audio/IAudioBackend.h"
#include "Audio/SpscRing.h"
#include "Audio/WavLoader.h"

namespace base {
using namespace base::audio;

namespace {
uint16_t BitsPerSampleOf(SampleFormat sf) {
  using SF = SampleFormat;
  switch (sf) {
    case SF::PCM_U8:
      return 8;
    case SF::PCM_S16:
      return 16;
    case SF::PCM_S24:
      return 24;
    case SF::PCM_S32:
      return 32;
    case SF::FLOAT32:
      return 32;
    case SF::FLOAT64:
      return 64;
    default:
      return 0;
  }
}

}  // namespace

class AudioSystem::Impl {
 public:
  explicit Impl(const InitDesc& cfg) : queue_(), cfg_(cfg) {
    backend_ = std::make_unique<XAudio2Backend>();
    const AudioEngineDesc bi{.pool_mono = cfg.pool_mono,
                             .pool_stereo = cfg.pool_stereo};
    backend_->Init(bi);
    backend_->SetWakeHandler(&WakeThunk, &wake_seq_);

    running_.store(true);
    worker_ = std::jthread([this] { this->ThreadMain(); });
  }

  ~Impl() { Shutdown(); }

  SoundHandle CreateSoundFromWavFile(std::string_view path) {
    WavData w;
    if (!LoadWav(path, w)) return 0;

    const auto& f = w.fmt;
    using SF = SampleFormat;

    if (f.channels == 0 || f.channels > 2) return 0;

    switch (f.sample_format) {
      case SF::PCM_U8:
      case SF::PCM_S16:
      case SF::PCM_S24:
      case SF::PCM_S32:
      case SF::FLOAT32:
      case SF::FLOAT64:
        break;
      default:
        return 0;
    }

    const uint16_t bits = BitsPerSampleOf(f.sample_format);
    const bool is_float =
        (f.sample_format == SF::FLOAT32 || f.sample_format == SF::FLOAT64);

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = is_float ? WAVE_FORMAT_IEEE_FLOAT : WAVE_FORMAT_PCM;
    wfx.nChannels = f.channels;
    wfx.nSamplesPerSec = f.sample_rate;
    wfx.wBitsPerSample = bits;
    const uint16_t bytes_per_sample = (bits == 24) ? 3 : (bits / 8);
    wfx.nBlockAlign = static_cast<WORD>(f.channels * bytes_per_sample);
    wfx.nAvgBytesPerSec = f.sample_rate * wfx.nBlockAlign;
    wfx.cbSize = 0;

    BackendSound s{};
    s.wfx = wfx;
    s.pcm = std::move(w.data);
    s.channels = f.channels;
    s.sample_rate = f.sample_rate;

    return backend_->CreateSound(s);
  }

  ChannelHandle PlayOneShot(const SoundHandle sid, const float volume,
                            const bool loop) {
    if (!sid) return 0;
    const ChannelHandle vid = ++cid_Gen_;
    Command c;
    c.type = Command::Type::Play;
    c.play = CmdPlay{vid, sid, volume, loop};
    queue_.push(c);
    WakeThunk(&wake_seq_);
    return vid;
  }
  void Stop(ChannelHandle vid, bool imm) {
    if (!vid) return;
    Command c;
    c.type = Command::Type::Stop;
    c.stop = CmdStop{vid, imm};
    queue_.push(c);
    WakeThunk(&wake_seq_);
  }
  void SetVolume(ChannelHandle vid, float v) {
    if (!vid) return;
    Command c;
    c.type = Command::Type::Volume;
    c.vol = CmdVol{vid, v};
    queue_.push(c);
    WakeThunk(&wake_seq_);
  }

 private:
  void Shutdown() {
    bool expected = true;
    if (running_.compare_exchange_strong(expected, false)) {
      Command c;
      c.type = Command::Type::Quit;
      c.quit = CmdQuit{};
      queue_.push(c);
      wake_seq_.fetch_add(1, std::memory_order_release);
      wake_seq_.notify_all();

      if (worker_.joinable()) worker_.join();
      backend_->Shutdown();
      backend_.reset();
    }
  }

  void ThreadMain() {
    CoInitGuard com;
    SetThreadDescription(GetCurrentThread(), L"AudioThread");
    using namespace std::chrono_literals;
    uint32_t seen = wake_seq_.load(std::memory_order_acquire);
    while (running_.load(std::memory_order_acquire)) {
      bool did_work = false;

      Command cmd;
      while (queue_.pop(cmd)) {
        switch (cmd.type) {
          case Command::Type::Play:
            backend_->Play(cmd.play.cid, cmd.play.sid, cmd.play.volume,
                           cmd.play.loop);
            break;
          case Command::Type::Stop:
            backend_->Stop(cmd.stop.cid, cmd.stop.immediate);
            break;
          case Command::Type::Volume:
            backend_->SetVolume(cmd.vol.cid, cmd.vol.volume);
            break;
          case Command::Type::Quit:
            running_.store(false, std::memory_order_release);
            break;
        }
        did_work = true;
      }

      backend_->ReclaimFinishedChannels();

      if (!running_.load(std::memory_order_acquire)) break;

      if (!did_work) {
        const uint32_t expected = seen;
        wake_seq_.wait(expected);
        seen = wake_seq_.load(std::memory_order_acquire);
      } else {
        seen = wake_seq_.load(std::memory_order_acquire);
      }
    }

    backend_->ReclaimFinishedChannels();
  }

 private:
  static void WakeThunk(void* u) noexcept {
    auto* p = static_cast<std::atomic<uint32_t>*>(u);
    p->fetch_add(1, std::memory_order_release);
    p->notify_one();
  }

  constexpr static size_t kQueueSize = 1u << 12;
  SpscRing<Command, kQueueSize> queue_{};
  std::unique_ptr<IAudioBackend> backend_;
  std::atomic<bool> running_{false};
  std::jthread worker_;
  std::atomic<ChannelHandle> cid_Gen_{0};
  InitDesc cfg_;
  std::atomic<uint32_t> wake_seq_{0};
};

std::unique_ptr<AudioSystem> AudioSystem::Create(const InitDesc& cfg) {
  auto p = std::unique_ptr<AudioSystem>(new AudioSystem());
  p->impl_ = std::make_unique<Impl>(cfg);
  return p;
}
AudioSystem::AudioSystem() = default;
AudioSystem::~AudioSystem() = default;

SoundHandle AudioSystem::CreateSoundFromWavFile(std::string_view path) {
  return impl_->CreateSoundFromWavFile(path);
}
void AudioSystem::DestroySound(SoundHandle) {}
ChannelHandle AudioSystem::PlayOneShot(SoundHandle s, float v, bool loop) {
  return impl_->PlayOneShot(s, v, loop);
}
void AudioSystem::Stop(ChannelHandle v, bool imm) { impl_->Stop(v, imm); }
void AudioSystem::SetVolume(ChannelHandle v, float vol) {
  impl_->SetVolume(v, vol);
}

}  // namespace base
