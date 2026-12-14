#include "audio/audio.h"

#include <tremor/ivorbisfile.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <vector>

namespace audio {
namespace {

// ---------------------------------------------------------------- effects
#pragma pack(push, 1)
struct SfxRec {  // sfx.bin v2 table entry (tools/extract.py)
    char name[32];
    u32 offset, samples;
    u16 rate, flags;
    float volume;
    s16 coefs[16];
    u16 header, pad;
};
#pragma pack(pop)
static_assert(sizeof(SfxRec) == 84, "SfxRec layout");

struct Voice {
    int sound = -1, id = -1, priority = 0;
    u64 started = 0;
    float gain = 1.f;
    ndspWaveBuf wb{};
    ndspAdpcmData adpcm{};
};

constexpr int kFirstSfxChannel = 1, kChannels = 24;
std::vector<SfxRec> gSfx;
std::vector<float> gSoundGain;
u8* gSfxData = nullptr;  // linear memory
Voice gVoices[kChannels];
int gNextVoiceId = kVoiceBase;
float gMaster = 1.f;
Status gStatus;
bool gNdspOk = false;

void applyMix(int ch, float vol) {
    float mix[12] = {};
    mix[0] = mix[1] = std::clamp(vol, 0.f, 1.f);
    ndspChnSetMix(ch, mix);
}

bool channelBusy(int ch) {
    const Voice& v = gVoices[ch];
    return v.id >= 0 && v.wb.status != NDSP_WBUF_DONE && v.wb.status != NDSP_WBUF_FREE;
}

// ---------------------------------------------------------------- music
constexpr int kMusicChannel = 0, kMusicBufs = 4, kMusicFrames = 4096;
struct Music {
    LightLock lock;
    Thread thread = nullptr;
    volatile bool quit = false;
    // requests from the game thread
    bool wantPlay = false, wantStop = false, wantLoop = true;
    std::string wantPath;
    float gain = 1.f;
    bool gainDirty = true;
    // decoder state (thread only)
    OggVorbis_File vf{};
    bool open = false, loop = true;
    int channels = 2;
    s16* pcm[kMusicBufs] = {};
    ndspWaveBuf wb[kMusicBufs]{};
    u64 decodeTicks = 0, decodedFrames = 0;
    int rate = 44100;
} gMusic;

std::string stemOf(const std::string& path) {
    std::string p = path;
    size_t s = p.find_last_of("/\\");
    if (s != std::string::npos) p = p.substr(s + 1);
    size_t d = p.find_last_of('.');
    if (d != std::string::npos) p = p.substr(0, d);
    return p;
}

// The game asks for "<working_directory>\Name.mp3"; the shipped files are Name.ogg.
std::string findMusicFile(const std::string& stem) {
    for (const char* dir : {"romfs:/music", "sdmc:/3ds/hm3ds/music"}) {
        std::string exact = std::string(dir) + "/" + stem + ".ogg";
        if (FILE* f = fopen(exact.c_str(), "rb")) { fclose(f); return exact; }
        if (DIR* d = opendir(dir)) {  // case-insensitive fallback
            while (dirent* e = readdir(d)) {
                std::string n = e->d_name;
                if (n.size() == stem.size() + 4 && strcasecmp(n.substr(0, stem.size()).c_str(), stem.c_str()) == 0 &&
                    strcasecmp(n.c_str() + stem.size(), ".ogg") == 0) {
                    closedir(d);
                    return std::string(dir) + "/" + n;
                }
            }
            closedir(d);
        }
    }
    return "";
}

void musicClose() {
    ndspChnWaveBufClear(kMusicChannel);
    if (gMusic.open) ov_clear(&gMusic.vf);
    gMusic.open = false;
    gStatus.musicPlaying = false;
}

bool musicOpen(const std::string& path, bool loop) {
    musicClose();
    std::string file = findMusicFile(stemOf(path));
    if (file.empty()) return false;
    FILE* f = fopen(file.c_str(), "rb");
    if (!f) return false;
    if (ov_open(f, &gMusic.vf, nullptr, 0) != 0) { fclose(f); return false; }  // vf owns f now
    vorbis_info* vi = ov_info(&gMusic.vf, -1);
    gMusic.channels = vi->channels;
    gMusic.rate = vi->rate;
    gMusic.loop = loop;
    gMusic.open = true;
    ndspChnReset(kMusicChannel);
    ndspChnSetInterp(kMusicChannel, NDSP_INTERP_LINEAR);
    ndspChnSetRate(kMusicChannel, (float)vi->rate);
    ndspChnSetFormat(kMusicChannel, vi->channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    applyMix(kMusicChannel, gMusic.gain * gMaster);
    for (auto& w : gMusic.wb) w.status = NDSP_WBUF_DONE;
    gStatus.musicPlaying = true;
    gStatus.track = stemOf(file);
    return true;
}

// Decode one buffer; false at end of stream (when not looping).
bool musicFill(int b) {
    u64 t0 = svcGetSystemTick();
    char* out = reinterpret_cast<char*>(gMusic.pcm[b]);
    int want = kMusicFrames * gMusic.channels * 2, got = 0, section;
    while (got < want) {
        long n = ov_read(&gMusic.vf, out + got, want - got, &section);
        if (n <= 0) {
            if (n == 0 && gMusic.loop) { ov_pcm_seek(&gMusic.vf, 0); continue; }
            break;
        }
        got += (int)n;
    }
    gMusic.decodeTicks += svcGetSystemTick() - t0;
    if (got <= 0) return false;
    int frames = got / (gMusic.channels * 2);
    gMusic.decodedFrames += frames;
    ndspWaveBuf& w = gMusic.wb[b];
    memset(&w, 0, sizeof w);
    w.data_pcm16 = gMusic.pcm[b];
    w.nsamples = frames;
    DSP_FlushDataCache(gMusic.pcm[b], got);
    ndspChnWaveBufAdd(kMusicChannel, &w);
    return true;
}

void musicThread(void*) {
    while (!gMusic.quit) {
        LightLock_Lock(&gMusic.lock);
        if (gMusic.wantStop) { musicClose(); gMusic.wantStop = false; }
        if (gMusic.wantPlay) {
            gMusic.wantPlay = false;
            if (!musicOpen(gMusic.wantPath, gMusic.wantLoop)) gStatus.musicPlaying = false;
        }
        if (gMusic.gainDirty) { applyMix(kMusicChannel, gMusic.gain * gMaster); gMusic.gainDirty = false; }
        if (gMusic.open) {
            for (int b = 0; b < kMusicBufs; ++b) {
                ndspWaveBuf& w = gMusic.wb[b];
                if (w.status == NDSP_WBUF_DONE || w.status == NDSP_WBUF_FREE) {
                    if (!musicFill(b)) { musicClose(); break; }
                }
            }
            if (gMusic.decodedFrames > 0)
                gStatus.decodeMsPerSec = (gMusic.decodeTicks * 1000.f / SYSCLOCK_ARM11) /
                                         (gMusic.decodedFrames / (float)gMusic.rate);
        }
        LightLock_Unlock(&gMusic.lock);
        svcSleepThread(4 * 1000 * 1000);  // 4 ms; 4 x 4096 frames = ~370 ms of buffer
    }
}

} // namespace

// ---------------------------------------------------------------- public
bool init(const char* sfxPath) {
    gStatus.ndsp = ndspInit();
    gNdspOk = R_SUCCEEDED(gStatus.ndsp);
    if (!gNdspOk) return false;
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspSetOutputCount(1);

    if (FILE* f = fopen(sfxPath, "rb")) {
        struct { char magic[4]; u16 version, count; } __attribute__((packed)) h;
        if (fread(&h, sizeof h, 1, f) == 1 && memcmp(h.magic, "HMSF", 4) == 0 && h.version == 2) {
            gSfx.resize(h.count);
            if (fread(gSfx.data(), sizeof(SfxRec), h.count, f) == h.count) {
                long start = ftell(f);
                fseek(f, 0, SEEK_END);
                long size = ftell(f) - start;
                fseek(f, start, SEEK_SET);
                gSfxData = static_cast<u8*>(linearAlloc(size));
                if (gSfxData && fread(gSfxData, 1, size, f) == (size_t)size) {
                    DSP_FlushDataCache(gSfxData, size);
                    gStatus.sounds = h.count;
                }
            }
        }
        fclose(f);
    }
    gSoundGain.assign(gSfx.size(), 1.f);

    // Music decoder thread: prefer the extra New 3DS core, then the system core, then the app core.
    LightLock_Init(&gMusic.lock);
    for (int b = 0; b < kMusicBufs; ++b)
        gMusic.pcm[b] = static_cast<s16*>(linearAlloc(kMusicFrames * 2 * sizeof(s16)));
    // Old 3DS has no core 2: asking for it there can bring the process down instead of failing.
    bool isNew = false;
    APT_CheckNew3DS(&isNew);
    for (int core : {2, 1, 0}) {
        if (core == 2 && !isNew) continue;
        gMusic.thread = threadCreate(musicThread, nullptr, 32 * 1024, 0x18, core, false);
        if (gMusic.thread) { gStatus.musicCore = core; break; }
    }
    return true;
}

void exit() {
    if (!gNdspOk) return;
    gMusic.quit = true;
    if (gMusic.thread) { threadJoin(gMusic.thread, U64_MAX); threadFree(gMusic.thread); }
    musicClose();
    for (int ch = 0; ch < kChannels; ++ch) ndspChnReset(ch);
    for (auto* p : gMusic.pcm) if (p) linearFree(p);
    if (gSfxData) linearFree(gSfxData);
    ndspExit();
}

const Status& status() { return gStatus; }
int soundCount() { return (int)gSfx.size(); }

int playSound(int sound, int priority, bool loop) {
    if (!gNdspOk || sound < 0 || sound >= (int)gSfx.size() || !gSfxData) return -1;
    // free channel, else steal the lowest-priority (then oldest) voice
    int ch = -1;
    for (int c = kFirstSfxChannel; c < kChannels && ch < 0; ++c)
        if (!channelBusy(c)) ch = c;
    if (ch < 0) {
        ch = kFirstSfxChannel;
        for (int c = kFirstSfxChannel; c < kChannels; ++c) {
            const Voice &a = gVoices[c], &b = gVoices[ch];
            if (a.priority < b.priority || (a.priority == b.priority && a.started < b.started)) ch = c;
        }
    }
    const SfxRec& s = gSfx[sound];
    Voice& v = gVoices[ch];
    ndspChnWaveBufClear(ch);
    ndspChnReset(ch);
    ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
    ndspChnSetRate(ch, (float)s.rate);
    ndspChnSetFormat(ch, NDSP_FORMAT_MONO_ADPCM);
    ndspChnSetAdpcmCoefs(ch, reinterpret_cast<u16*>(const_cast<s16*>(s.coefs)));
    v.sound = sound;
    v.id = gNextVoiceId++;
    v.priority = priority;
    v.started = svcGetSystemTick();
    v.gain = s.volume * gSoundGain[sound];
    applyMix(ch, v.gain * gMaster);
    v.adpcm = ndspAdpcmData{};
    v.adpcm.index = s.header;
    memset(&v.wb, 0, sizeof v.wb);
    v.wb.data_adpcm = gSfxData + s.offset;
    v.wb.nsamples = s.samples;
    v.wb.adpcm_data = &v.adpcm;
    v.wb.looping = loop;
    ndspChnWaveBufAdd(ch, &v.wb);
    return v.id;
}

bool soundPlaying(int sound) {
    for (int c = kFirstSfxChannel; c < kChannels; ++c)
        if (gVoices[c].sound == sound && channelBusy(c)) return true;
    return false;
}

bool voicePlaying(int voice) {
    for (int c = kFirstSfxChannel; c < kChannels; ++c)
        if (gVoices[c].id == voice) return channelBusy(c);
    return false;
}

void stopSound(int sound) {
    for (int c = kFirstSfxChannel; c < kChannels; ++c)
        if (gVoices[c].sound == sound) { ndspChnWaveBufClear(c); gVoices[c].id = -1; gVoices[c].sound = -1; }
}

void stopVoice(int voice) {
    for (int c = kFirstSfxChannel; c < kChannels; ++c)
        if (gVoices[c].id == voice) { ndspChnWaveBufClear(c); gVoices[c].id = -1; gVoices[c].sound = -1; }
}

void setSoundGain(int sound, float gain) {
    if (sound < 0 || sound >= (int)gSoundGain.size()) return;
    gSoundGain[sound] = gain;
    for (int c = kFirstSfxChannel; c < kChannels; ++c)
        if (gVoices[c].sound == sound) { gVoices[c].gain = gSfx[sound].volume * gain; applyMix(c, gVoices[c].gain * gMaster); }
}

void setVoiceGain(int voice, float gain) {
    for (int c = kFirstSfxChannel; c < kChannels; ++c)
        if (gVoices[c].id == voice) { gVoices[c].gain = gain; applyMix(c, gain * gMaster); }
}

void setVoicePitch(int voice, float pitch) {
    for (int c = kFirstSfxChannel; c < kChannels; ++c)
        if (gVoices[c].id == voice && gVoices[c].sound >= 0)
            ndspChnSetRate(c, gSfx[gVoices[c].sound].rate * std::max(0.05f, pitch));
}

void stopAll() {
    for (int c = kFirstSfxChannel; c < kChannels; ++c) { ndspChnWaveBufClear(c); gVoices[c].id = -1; gVoices[c].sound = -1; }
    stopMusic();
}

void setMasterGain(float gain) {
    gMaster = std::clamp(gain, 0.f, 1.f);
    for (int c = kFirstSfxChannel; c < kChannels; ++c) if (gVoices[c].id >= 0) applyMix(c, gVoices[c].gain * gMaster);
    LightLock_Lock(&gMusic.lock);
    gMusic.gainDirty = true;
    LightLock_Unlock(&gMusic.lock);
}

bool playMusic(const std::string& path, bool loop) {
    if (!gNdspOk) return false;
    LightLock_Lock(&gMusic.lock);
    gMusic.wantPath = path;
    gMusic.wantLoop = loop;
    gMusic.wantPlay = true;
    gMusic.wantStop = false;
    gStatus.musicPlaying = true;  // optimistic until the thread opens it
    gStatus.track = stemOf(path);
    LightLock_Unlock(&gMusic.lock);
    return true;
}

void stopMusic() {
    if (!gNdspOk) return;
    LightLock_Lock(&gMusic.lock);
    gMusic.wantStop = true;
    gMusic.wantPlay = false;
    gStatus.musicPlaying = false;
    LightLock_Unlock(&gMusic.lock);
}

bool musicPlaying() { return gStatus.musicPlaying; }

void setMusicGain(float gain) {
    LightLock_Lock(&gMusic.lock);
    gMusic.gain = std::clamp(gain, 0.f, 1.f);
    gMusic.gainDirty = true;
    LightLock_Unlock(&gMusic.lock);
}

} // namespace audio
