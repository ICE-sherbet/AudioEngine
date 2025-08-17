#pragma once
#include <string_view>

#include "AudioTypes.h"

namespace base::audio {

bool LoadWav(std::string_view path, WavData& out);

}  // namespace audio
