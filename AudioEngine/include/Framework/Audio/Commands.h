#pragma once
#include "AudioTypes.h"

namespace base::audio {

struct CmdPlay {
  ChannelHandle cid;
  SoundHandle sid;
  float volume;
  bool loop;
};
struct CmdStop {
  ChannelHandle cid;
  bool immediate;
};
struct CmdVol {
  ChannelHandle cid;
  float volume;
};
struct CmdQuit {};

struct Command {
  enum class Type : uint8_t { Play, Stop, Volume, Quit } type;
  union {
    CmdPlay play;
    CmdStop stop;
    CmdVol vol;
    CmdQuit quit;
  };
};

}  // namespace base::audio
