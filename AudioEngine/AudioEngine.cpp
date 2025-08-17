#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <chrono>
#include <iostream>
#include <thread>

#include "Audio/AudioSystem.h"

int main() {
  std::cout << "Hello World!\n";

  using namespace base;
  using namespace base::audio;
  auto audio = AudioSystem::Create({.pool_mono = 32, .pool_stereo = 32});

  SoundHandle se =
      audio->CreateSoundFromWavFile("se.wav");  // 48k/PCM16/mono or stereo
  SoundHandle bgm = audio->CreateSoundFromWavFile("bgm.wav");

  auto vbgm = audio->PlayOneShot(bgm, 0.4f, /*loop=*/true);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));

  for (int i = 0; i < 1; i++) {
    audio->PlayOneShot(se, 0.8f, false);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
  }

  // audio->SetVolume(vbgm, 0.2f);
  std::this_thread::sleep_for(std::chrono::seconds(2));
  audio->Stop(vbgm);

  std::cout << "done\n";
  return 0;


}
