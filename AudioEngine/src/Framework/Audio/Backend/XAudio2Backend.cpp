#include "Audio/Backend/XAudio2Backend.h"

#include <cstdio>
#include <ranges>
#include <stdexcept>

#ifndef HR_CHECK
#define HR_CHECK(x)                                                           \
  do {                                                                        \
    HRESULT __hr = (x);                                                       \
    if (FAILED(__hr)) {                                                       \
      char buf[256];                                                          \
      std::snprintf(buf, sizeof(buf), "HR 0x%08X at %s:%d\n", (unsigned)__hr, \
                    __FILE__, __LINE__);                                      \
      OutputDebugStringA(buf);                                                \
      throw std::runtime_error(buf);                                          \
    }                                                                         \
  } while (0)
#endif

namespace base::audio {
namespace {
void Float64ToFloat32(const double* src, size_t n, std::vector<uint8_t>& dst) {
  dst.resize(n * sizeof(float));
  auto* d = reinterpret_cast<float*>(dst.data());
  for (size_t i = 0; i < n; i++) d[i] = static_cast<float>(src[i]);
}

void BuildWaveFormatFor(const FormatKey& k, WAVEFORMATEX& wfx,
                        WAVEFORMATEXTENSIBLE& wfxe, bool& useExt) {
  const WORD bps = k.bits;
  const WORD bytes_per_sample = (bps == 24) ? 3 : (bps / 8);
  const DWORD nBlockAlign = (DWORD)k.channels * bytes_per_sample;
  const DWORD nAvgBytes = k.sampleRate * nBlockAlign;
  const bool needExt = (k.channels > 2) || (k.channelMask != 0);
  useExt = needExt;
  if (!needExt) {
    wfx.wFormatTag = (k.isFloat ? WAVE_FORMAT_IEEE_FLOAT : WAVE_FORMAT_PCM);
    wfx.nChannels = k.channels;
    wfx.nSamplesPerSec = k.sampleRate;
    wfx.wBitsPerSample = bps;
    wfx.nBlockAlign = (WORD)nBlockAlign;
    wfx.nAvgBytesPerSec = nAvgBytes;
    wfx.cbSize = 0;
  } else {
    auto& format = wfxe.Format;
    format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format.nChannels = k.channels;
    format.nSamplesPerSec = k.sampleRate;
    format.wBitsPerSample = bps;
    format.nBlockAlign = (WORD)nBlockAlign;
    format.nAvgBytesPerSec = nAvgBytes;
    format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wfxe.Samples.wValidBitsPerSample = bps;
    wfxe.dwChannelMask = k.channelMask;
    wfxe.SubFormat = (k.isFloat ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT
                                : KSDATAFORMAT_SUBTYPE_PCM);
  }
}
}  // namespace

bool XAudio2Backend::Init(const AudioEngineDesc& desc) {
  CoInitGuard com;
  if (!com.ok()) {
    return false;
  }

  cfg_ = desc;
  HR_CHECK(XAudio2Create(&xaudio_, 0, XAUDIO2_DEFAULT_PROCESSOR));
  HR_CHECK(xaudio_->CreateMasteringVoice(&master_, XAUDIO2_DEFAULT_CHANNELS,
                                         XAUDIO2_DEFAULT_SAMPLERATE));
  return true;
}

void XAudio2Backend::Shutdown() {
  for (auto& pool : pools_ | std::views::values) {
    for (size_t i = 0; i < pool.count; ++i) {
      auto& v = pool.voices[i];
      if (v.xvoice) {
        v.xvoice->Stop(0);
        v.xvoice->FlushSourceBuffers();
        v.xvoice->DestroyVoice();
        v.xvoice = nullptr;
      }
      v.in_use.store(false);
      v.finished.store(false);
      v.cid = 0;
    }
    pool.voices.reset();
    pool.count = 0;
  }
  pools_.clear();
  active_.clear();
  if (master_) {
    master_->DestroyVoice();
    master_ = nullptr;
  }
  if (xaudio_) {
    xaudio_->Release();
    xaudio_ = nullptr;
  }
  sounds_.clear();
}

SoundHandle XAudio2Backend::CreateSound(const BackendSound& in_sound) {
  SoundInt& s = sounds_.emplace_back();
  s.srcWfx = in_sound.wfx;
  const auto pcm_size = in_sound.pcm.size();
  s.srcData.resize(pcm_size);
  memcpy(s.srcData.data(), in_sound.pcm.data(), pcm_size);
  s.channels = in_sound.channels;
  s.sampleRate = in_sound.sample_rate;
  s.bitsPerSample = in_sound.wfx.wBitsPerSample;

  bool is_float = (in_sound.wfx.wFormatTag == WAVE_FORMAT_IEEE_FLOAT);
  if (is_float && in_sound.wfx.wBitsPerSample == 64) {
    const size_t samples = (s.srcData.size() / sizeof(double));
    Float64ToFloat32(reinterpret_cast<const double*>(s.srcData.data()), samples,
                     s.converted);
    s.pData = s.converted.data();
    s.dataBytes = static_cast<uint32_t>(s.converted.size());
    s.bitsPerSample = 32;
    is_float = true;
  } else {
    s.pData = s.srcData.data();
    s.dataBytes = static_cast<uint32_t>(s.srcData.size());
  }

  s.key.sampleRate = s.sampleRate;
  s.key.channels = s.channels;
  s.key.bits = s.bitsPerSample;
  s.key.isFloat = is_float ? 1 : 0;
  s.key.channelMask = 0;

  sounds_.push_back(std::move(s));
  return static_cast<SoundHandle>(sounds_.size());
}

void XAudio2Backend::DestroySound(SoundHandle) {}

bool XAudio2Backend::EnsurePool(const FormatKey& key, size_t count_hint,
                                VoicePool** out) {
  auto it = pools_.find(key);
  if (it != pools_.end()) {
    *out = &it->second;
    return true;
  }

  VoicePool p{};
  BuildWaveFormatFor(key, p.wfx, p.wfxe, p.useExt);
  const size_t N = count_hint ? count_hint : 32;
  p.voices = std::make_unique<Voice[]>(N);
  p.count = N;
  for (size_t i = 0; i < N; ++i) {
    auto& v = p.voices[i];
    v.channels = key.channels;
    v.in_use.store(false, std::memory_order_relaxed);
    v.finished.store(false, std::memory_order_relaxed);
    WAVEFORMATEX* pf = p.useExt ? (WAVEFORMATEX*)&p.wfxe : &p.wfx;
    HR_CHECK(xaudio_->CreateSourceVoice(&v.xvoice, pf, 0,
                                        XAUDIO2_DEFAULT_FREQ_RATIO, &cb_));
  }
  auto [pos, ok] = pools_.emplace(key, std::move(p));
  if (!ok) return false;
  *out = &pos->second;
  return true;
}

XAudio2Backend::Voice* XAudio2Backend::TryAllocFrom(VoicePool& pool) {
  for (size_t i = 0; i < pool.count; ++i) {
    auto& v = pool.voices[i];
    bool expected = false;
    if (v.in_use.compare_exchange_strong(expected, true,
                                        std::memory_order_acq_rel)) {
      v.finished.store(false, std::memory_order_release);
      return &v;
    }
  }
  return nullptr;
}

XAudio2Backend::Voice* XAudio2Backend::FindActive(const ChannelHandle cid) {
  if (!cid) return nullptr;
  const auto it = active_.find(cid);
  if (it != active_.end()) return it->second;
  for (auto& pool : pools_ | std::views::values) {
    for (size_t i = 0; i < pool.count; ++i) {
      auto& v = pool.voices[i];
      if (v.in_use.load(std::memory_order_acquire) && v.cid == cid) {
        active_[cid] = &v;
        return &v;
      }
    }
  }
  return nullptr;
}

bool XAudio2Backend::Play(const ChannelHandle cid, const SoundHandle sid,
                          const float volume, const bool loop) {
  if (sid == 0 || sid > sounds_.size()) return false;
  SoundInt& s = sounds_[sid - 1];

  VoicePool* pool = nullptr;
  const size_t hint = (s.channels == 1) ? cfg_.pool_mono : cfg_.pool_stereo;
  if (!EnsurePool(s.key, hint, &pool)) return false;

  Voice* v = TryAllocFrom(*pool);
  if (!v) return false;
  v->cid = cid;
  active_[cid] = v;

  XAUDIO2_BUFFER xb{};
  xb.pAudioData = s.pData;
  xb.AudioBytes = s.dataBytes;
  xb.Flags = XAUDIO2_END_OF_STREAM;
  xb.pContext = v;
  if (loop) {
    xb.LoopBegin = 0;
    xb.LoopLength = 0;
    xb.LoopCount = XAUDIO2_LOOP_INFINITE;
  }

  HR_CHECK(v->xvoice->SubmitSourceBuffer(&xb, nullptr));
  HR_CHECK(v->xvoice->SetVolume(volume));
  HR_CHECK(v->xvoice->Start(0));
  return true;
}

void XAudio2Backend::Stop(ChannelHandle cid, bool) {
  if (auto* v = FindActive(cid)) {
    v->xvoice->Stop(0);
    v->xvoice->FlushSourceBuffers();
    v->finished.store(false, std::memory_order_release);
    v->in_use.store(false, std::memory_order_release);
    active_.erase(cid);
    v->cid = 0;
  }
}

void XAudio2Backend::SetVolume(ChannelHandle cid, float vol) {
  if (auto* v = FindActive(cid)) {
    v->xvoice->SetVolume(vol);
  }
}

void XAudio2Backend::ReclaimFinishedChannels() {
  for (auto& kv : pools_) {
    auto& pool = kv.second;
    for (size_t i = 0; i < pool.count; ++i) {
      auto& v = pool.voices[i];
      if (v.in_use.load(std::memory_order_acquire) &&
          v.finished.load(std::memory_order_acquire)) {
        v.xvoice->Stop(0);
        v.xvoice->FlushSourceBuffers();
        v.finished.store(false, std::memory_order_release);
        v.in_use.store(false, std::memory_order_release);
        active_.erase(v.cid);
        v.cid = 0;
      }
    }
  }
}

void XAudio2Backend::SetWakeHandler(WakeFn fn, void* user)
{
  wakeFn_ = fn;
  wakeUser_ = user;
  cb_.wakeFn = fn;
  cb_.wakeUser = user;
}
}  // namespace base::audio
