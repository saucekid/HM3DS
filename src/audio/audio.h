#pragma once

#include <3ds.h>

#include <string>

// NDSP audio: sound effects (DSP-ADPCM, decoded by the DSP) on channels 1..23 and one streamed
// music track (Ogg Vorbis via Tremor, decoded on a worker thread) on channel 0.
namespace audio {

struct Status {
    Result ndsp = 0;          // ndspInit() result (needs sdmc:/3ds/dspfirm.cdc on hardware)
    int sounds = 0;           // effects loaded
    int musicCore = -1;       // core the music decoder thread runs on
    bool musicPlaying = false;
    std::string track;        // current track stem
    float decodeMsPerSec = 0; // decoder CPU time per second of audio (profiling)
};

bool init(const char* sfxPath);
void exit();
const Status& status();

// ---- effects (GameMaker sound indices) ----
// Returns a voice id (>= kVoiceBase) or -1.
constexpr int kVoiceBase = 400000;
int playSound(int sound, int priority, bool loop);
bool soundPlaying(int sound);        // any voice of this sound
bool voicePlaying(int voice);
void stopSound(int sound);
void stopVoice(int voice);
void setSoundGain(int sound, float gain);   // default gain for new and current voices
void setVoiceGain(int voice, float gain);
void setVoicePitch(int voice, float pitch);
void stopAll();
void setMasterGain(float gain);
int soundCount();

// ---- music (one stream) ----
bool playMusic(const std::string& path, bool loop);  // path as the game builds it; mapped to the .ogg
void stopMusic();
bool musicPlaying();
void setMusicGain(float gain);

} // namespace audio
