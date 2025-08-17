#include "Audio/WavLoader.h"

#include <fstream>
#include <bit>

namespace base::audio {
namespace {

SampleFormat ToSampleFormat(WORD format_tag, WORD bits,
                            const GUID* sub = nullptr) {
  auto is_pcm = [&] {
    if (format_tag == WAVE_FORMAT_PCM) return true;
    if (format_tag == WAVE_FORMAT_EXTENSIBLE && sub &&
        IsEqualGUID(*sub, KSDATAFORMAT_SUBTYPE_PCM))
      return true;
    return false;
  };
  auto is_float = [&] {
    if (format_tag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (format_tag == WAVE_FORMAT_EXTENSIBLE && sub &&
        IsEqualGUID(*sub, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT))
      return true;
    return false;
  };
  if (is_pcm()) {
    switch (bits) {
      case 8:
        return SampleFormat::PCM_U8;
      case 16:
        return SampleFormat::PCM_S16;
      case 24:
        return SampleFormat::PCM_S24;
      case 32:
        return SampleFormat::PCM_S32;
      default:
        return SampleFormat::UNKNOWN;
    }
  }
  if (is_float()) {
    return (bits == 64) ? SampleFormat::FLOAT64 : SampleFormat::FLOAT32;
  }
  if (format_tag == WAVE_FORMAT_ADPCM) {
    return SampleFormat::MS_ADPCM;
  }
  return SampleFormat::UNKNOWN;
}
}  // namespace

bool LoadWav(std::string_view path, WavData& out) {
  std::ifstream ifs(std::string(path), std::ios::binary | std::ios::ate);
  if (!ifs) return false;

  const std::streamoff end = ifs.tellg();
  if (end < 12) return false;

  std::vector<uint8_t> buf(static_cast<size_t>(end));
  ifs.seekg(0, std::ios::beg);
  if (!ifs.read(reinterpret_cast<char*>(buf.data()),
                static_cast<std::streamsize>(buf.size()))) {
    return false;
  }

  auto rd_u32 = [](const uint8_t* p) -> uint32_t {
    uint32_t v;
    std::memcpy(&v, p, 4);
    if constexpr (std::endian::native != std::endian::little) {
      v = (v >> 24) | ((v >> 8) & 0x0000FF00u) | ((v << 8) & 0x00FF0000u) |
          (v << 24);
    }
    return v;
  };
  auto id_eq = [](const uint8_t* p, const char(&tag)[5]) -> bool {
    return std::memcmp(p, tag, 4) == 0;
  };
  auto align2 = [](uint32_t n) -> uint32_t { return (n + 1u) & ~1u; };

  size_t cur = 0;
  auto ensure = [&](size_t n) { return cur + n <= buf.size(); };

  if (!ensure(12)) return false;
  if (!id_eq(&buf[cur], "RIFF")) return false;
  const uint32_t riffSize = rd_u32(&buf[cur + 4]);
  (void)riffSize;
  if (!id_eq(&buf[cur + 8], "WAVE")) return false;
  cur += 12;

  bool gotFmt = false, gotData = false;
  WAVEFORMATEX wfx{};
  WAVEFORMATEXTENSIBLE wfxe{};
  bool isExt = false;
  std::vector<uint8_t> pcmData;
  uint32_t factSamplesPerChan = 0;

  while (ensure(8)) {
    const uint8_t* cid = &buf[cur];
    const uint32_t csz = rd_u32(&buf[cur + 4]);
    cur += 8;
    if (!ensure(csz)) return false;

    if (id_eq(cid, "fmt ")) {
      if (csz < 16) return false;
      std::memcpy(&wfx, &buf[cur], 16);
      if (wfx.wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
          csz >= sizeof(WAVEFORMATEXTENSIBLE)) {
        std::memcpy(&wfxe, &buf[cur], sizeof(WAVEFORMATEXTENSIBLE));
        isExt = true;
      }
      // 余剰はスキップ（偶数境界）
      cur += align2(csz);
      gotFmt = true;
      continue;
    }
    if (id_eq(cid, "data")) {
      pcmData.assign(&buf[cur], &buf[cur] + csz);
      cur += align2(csz);
      gotData = true;
      if (gotFmt) break;
      continue;
    }
    if (id_eq(cid, "fact")) {
      if (csz >= 4) {
        factSamplesPerChan = rd_u32(&buf[cur]);
      }
      cur += align2(csz);
      continue;
    }
    cur += align2(csz);
  }

  if (!gotFmt || !gotData) return false;

  const WORD tag = isExt ? wfxe.Format.wFormatTag : wfx.wFormatTag;
  const WORD ch = isExt ? wfxe.Format.nChannels : wfx.nChannels;
  const DWORD sr = isExt ? wfxe.Format.nSamplesPerSec : wfx.nSamplesPerSec;
  const WORD bits = isExt ? wfxe.Format.wBitsPerSample : wfx.wBitsPerSample;
  const WORD vbits = isExt ? wfxe.Samples.wValidBitsPerSample : bits;
  const DWORD mask = isExt ? wfxe.dwChannelMask : 0;
  const GUID* sub = isExt ? &wfxe.SubFormat : nullptr;

  out.fmt.sample_rate = sr;
  out.fmt.channels = ch;
  out.fmt.bits_per_sample = bits;
  out.fmt.valid_bits_per_sample = vbits;
  out.fmt.channel_mask = mask;
  out.fmt.block_align = isExt ? wfxe.Format.nBlockAlign : wfx.nBlockAlign;
  out.fmt.avg_bytes_per_sec =
      isExt ? wfxe.Format.nAvgBytesPerSec : wfx.nAvgBytesPerSec;
  out.fmt.sample_format = ToSampleFormat(tag, bits, sub);

  if (out.fmt.sample_format == SampleFormat::UNKNOWN) return false;

  out.data = std::move(pcmData);
  return true;
}

}  // namespace base::audio
