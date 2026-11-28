// Builtins: GameMaker Studio 1.4 audio on the 3DS mixer (src/audio).
// Sound resources are effect indices; audio_create_stream() returns stream ids the game then
// plays with audio_play_sound(), which is how its music scripts (sxeasy_*) work.
#include <string>
#include <vector>

#include "audio/audio.h"
#include "gm/runtime.h"

using gm::Inst;
using gm::Value;
#define A(n) gm::arg(args, n)
#define N(n) gm::arg(args, n).num()

namespace {
constexpr int kStreamBase = 300000;   // audio_create_stream ids
constexpr int kMusicVoice = 399999;   // the voice id returned for the playing stream
std::vector<std::string> streams;
int currentStream = -1;

bool isStream(int id) { return id >= kStreamBase && id < kStreamBase + (int)streams.size(); }
}

GMFUNC(audio_create_stream) {
    (void)self; (void)other;
    streams.push_back(A(0).toString());
    return Value((double)(kStreamBase + streams.size() - 1));
}
GMFUNC(audio_destroy_stream) {
    (void)self; (void)other;
    int id = A(0).inum();
    if (id == currentStream) { audio::stopMusic(); currentStream = -1; }
    return Value();
}
GMFUNC(audio_play_sound) {
    (void)self; (void)other;
    int s = A(0).inum();
    if (isStream(s)) {
        audio::playMusic(streams[s - kStreamBase], gm::truthy(A(2)));
        currentStream = s;
        return Value((double)kMusicVoice);
    }
    return Value((double)audio::playSound(s, A(1).inum(), gm::truthy(A(2))));
}
GMFUNC(audio_play_sound_at) {  // positional: play non-positionally (x,y,z,falloff args ignored)
    (void)self; (void)other;
    return Value((double)audio::playSound(A(0).inum(), A(8).inum(), gm::truthy(A(7))));
}
GMFUNC(sound_play) { (void)self; (void)other; return Value((double)audio::playSound(A(0).inum(), 0, false)); }
GMFUNC(sound_loop) { (void)self; (void)other; return Value((double)audio::playSound(A(0).inum(), 0, true)); }
GMFUNC(sound_stop) { (void)self; (void)other; audio::stopSound(A(0).inum()); return Value(); }
GMFUNC(sound_exists) { (void)self; (void)other; int s = A(0).inum(); return Value(s >= 0 && s < audio::soundCount()); }

GMFUNC(audio_is_playing) {
    (void)self; (void)other;
    int id = A(0).inum();
    if (id == kMusicVoice || isStream(id)) return Value(audio::musicPlaying());
    if (id >= audio::kVoiceBase) return Value(audio::voicePlaying(id));
    return Value(audio::soundPlaying(id));
}
GMFUNC(audio_stop_sound) {
    (void)self; (void)other;
    int id = A(0).inum();
    if (id == kMusicVoice || isStream(id)) audio::stopMusic();
    else if (id >= audio::kVoiceBase) audio::stopVoice(id);
    else audio::stopSound(id);
    return Value();
}
GMFUNC(audio_stop_all) { (void)self; (void)other; (void)args; audio::stopAll(); return Value(); }
GMFUNC(audio_sound_gain) {  // fade time (arg 2) is applied immediately
    (void)self; (void)other;
    int id = A(0).inum();
    float g = (float)N(1);
    if (id == kMusicVoice || isStream(id)) audio::setMusicGain(g);
    else if (id >= audio::kVoiceBase) audio::setVoiceGain(id, g);
    else audio::setSoundGain(id, g);
    return Value();
}
GMFUNC(audio_sound_pitch) {
    (void)self; (void)other;
    int id = A(0).inum();
    if (id >= audio::kVoiceBase) audio::setVoicePitch(id, (float)N(1));
    return Value();
}
GMFUNC(audio_master_gain) { (void)self; (void)other; audio::setMasterGain((float)N(0)); return Value(); }
GMFUNC(audio_pause_sound) { (void)self; (void)other; (void)args; return Value(); }
GMFUNC(audio_resume_sound) { (void)self; (void)other; (void)args; return Value(); }
GMFUNC(audio_exists) { (void)self; (void)other; int s = A(0).inum(); return Value(isStream(s) || (s >= 0 && s < audio::soundCount())); }
