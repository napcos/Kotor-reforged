// Sound: the functions of the Miles Sound System that the game uses, on top of SDL.
// Effects are held decoded; music and voices in MP3 are decoded while they play.
#include "audio.hpp"
#include "files.hpp"
#include "reverb.hpp"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#include "../third_party/minimp3/minimp3.h"

namespace {
using i16 = int16_t;
constexpr int RATE = 44100;
enum { DONE = 2, PLAYING = 4, STOPPED = 8 };

struct Vector { float x = 0, y = 0, z = 0; };
Vector operator-(Vector a, Vector b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float dot(Vector a, Vector b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vector cross(Vector a, Vector b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// ---- Formats
struct Sound {
    std::vector<i16> pcm;           // all of a WAV, or the part of an MP3 around the current place
    int channels = 1, rate = 22050;
    u32 frame_bytes = 2;            // in the original data, for places given in bytes
};
struct Wave { u32 format = 0, channels = 0, rate = 0, block = 0, bits = 0, data = 0, size = 0; };   // data: offset

u32 word(const u8 *p) { u32 v; std::memcpy(&v, p, 4); return v; }
u32 half(const u8 *p) { return p[0] | p[1] << 8; }

size_t riff_size(const u8 *p) { return size_t(word(p + 4)) + 8; }     // as the file says; its memory has no other bound here
bool parse_wave(const u8 *p, size_t size, Wave &w) {
    if (size < 12 || std::memcmp(p, "RIFF", 4) || std::memcmp(p + 8, "WAVE", 4)) return false;
    for (size_t at = 12; at + 8 <= size;) {
        u32 n = word(p + at + 4);
        if (!std::memcmp(p + at, "fmt ", 4) && at + 24 <= size) {
            w.format = half(p + at + 8); w.channels = half(p + at + 10); w.rate = word(p + at + 12); w.block = half(p + at + 20); w.bits = half(p + at + 22);
        } else if (!std::memcmp(p + at, "data", 4)) {
            w.data = u32(at + 8); w.size = u32(std::min<size_t>(n, size - at - 8));
            return w.format && w.channels >= 1 && w.channels <= 2 && w.rate;
        }
        at += 8 + size_t(n) + (n & 1);
    }
    return false;
}

// IMA ADPCM as in WAV files: blocks that begin with the state of each channel
std::vector<i16> decode_ima(const u8 *p, u32 size, u32 channels, u32 block) {
    static const int step[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
        157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272,
        2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385,
        24623, 27086, 29794, 32767};
    static const int change[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
    std::vector<i16> out;
    if (block < 4 * channels) return out;
    for (u32 at = 0; at + 4 * channels <= size; at += block) {
        u32 n = std::min(block, size - at);
        int value[2], index[2];
        for (u32 c = 0; c < channels; c++) {
            value[c] = i16(half(p + at + 4 * c)); index[c] = std::min<int>(p[at + 4 * c + 2], 88);
            out.push_back(i16(value[c]));
        }
        for (u32 g = 4 * channels; g + 4 * channels <= n; g += 4 * channels) {
            size_t start = out.size();
            out.resize(start + 8 * channels);
            for (u32 c = 0; c < channels; c++)
                for (u32 i = 0; i < 8; i++) {
                    int code = p[at + g + 4 * c + i / 2] >> (i & 1 ? 4 : 0) & 15, s = step[index[c]], d = s >> 3;
                    if (code & 1) d += s >> 2;
                    if (code & 2) d += s >> 1;
                    if (code & 4) d += s;
                    value[c] = std::clamp(value[c] + (code & 8 ? -d : d), -32768, 32767);
                    index[c] = std::clamp(index[c] + change[code & 7], 0, 88);
                    out[start + i * channels + c] = i16(value[c]);
                }
        }
    }
    return out;
}

bool decode_wave(const u8 *p, size_t size, Sound &s) {
    Wave w;
    if (!parse_wave(p, size, w)) return false;
    const u8 *d = p + w.data;
    s.channels = int(w.channels); s.rate = int(w.rate);
    s.frame_bytes = std::max(1u, w.bits / 8 * w.channels);
    if (w.format == 1 && w.bits == 16) { s.pcm.resize(w.size / 2 / w.channels * w.channels); std::memcpy(s.pcm.data(), d, s.pcm.size() * 2); }
    else if (w.format == 1 && w.bits == 8) { s.pcm.resize(w.size / w.channels * w.channels); for (size_t i = 0; i < s.pcm.size(); i++) s.pcm[i] = i16((d[i] - 128) * 256); }
    else if (w.format == 0x11) { s.pcm = decode_ima(d, w.size, w.channels, w.block); s.frame_bytes = 2 * w.channels; }
    else return false;
    return true;
}

// where the MP3 data begins, or -1: alone, inside a WAV, or after the short false WAV header of many files of the game
int find_mp3(const std::vector<u8> &d) {
    Wave w;
    if (d.size() > 58 && !std::memcmp(d.data(), "RIFF", 4)) {
        if (word(d.data() + 4) == 50) return 58;
        if (parse_wave(d.data(), d.size(), w)) return w.format == 0x55 ? int(w.data) : -1;
        return -1;
    }
    return 0;
}

struct Mp3 {
    std::vector<u8> data;
    size_t start = 0, at = 0;
    mp3dec_t decoder;
    u32 total_ms = 0;
    bool open() {
        int s = find_mp3(data);
        if (s < 0) return false;
        start = at = size_t(s);
        mp3dec_init(&decoder);
        mp3dec_frame_info_t info;
        double ms = 0;
        bool any = false;
        for (size_t p = start; p < data.size();) {
            int n = mp3dec_decode_frame(&decoder, &data[p], int(data.size() - p), nullptr, &info);
            if (!info.frame_bytes) break;
            if (n && info.hz) { ms += n * 1000.0 / info.hz; any = true; }
            p += size_t(info.frame_bytes);
        }
        mp3dec_init(&decoder);
        total_ms = u32(ms);
        return any;
    }
    void seek(size_t to) { at = std::max(start, std::min(to, data.size())); mp3dec_init(&decoder); }
    bool next(Sound &s) {           // adds one frame of sound; false at the end
        while (at < data.size()) {
            mp3dec_frame_info_t info;
            i16 out[MINIMP3_MAX_SAMPLES_PER_FRAME];
            int n = mp3dec_decode_frame(&decoder, &data[at], int(data.size() - at), out, &info);
            if (!info.frame_bytes) return false;
            at += size_t(info.frame_bytes);
            if (!n) continue;
            if (info.channels != s.channels) { s.pcm.clear(); s.channels = info.channels; }
            s.rate = info.hz; s.frame_bytes = 2 * u32(s.channels);
            s.pcm.insert(s.pcm.end(), out, out + n * info.channels);
            return true;
        }
        return false;
    }
};

// ---- Voices and the mixer
struct Voice {
    Sound sound;
    std::unique_ptr<Mp3> mp3;
    int status = DONE, loops = 1;           // loops 0: for ever
    bool spatial = false;
    bool feed = false;                      // the sound of a movie: more may come
    double place = 0;                       // in frames of sound.pcm
    int rate = 0;                           // 0: that of the sound
    float left = 1, right = 1;
    float volume = 1, nearest = 1, farthest = 200, hidden = 0;
    float echo = 0, now_echo = 0;           // how much of it goes to the echo of the room
    Vector position;
    float now_left = 0, now_right = 0, low[2] = {0, 0};
    bool fresh = true;                      // begins with its volume, without a fade

    void rewind() {
        place = 0;
        if (mp3) { mp3->seek(0); sound.pcm.clear(); }
    }
};
std::mutex lock;
std::map<u32, std::unique_ptr<Voice>> voices;
u32 next_voice = 0x5000;
SDL_AudioDeviceID device;
struct { Vector position, front{0, 0, 1}, up{0, 1, 0}; } listener;
float rolloff = 1;

// The echo of the room where the camera is. On a change the old one fades by itself, and only the new one is fed.
constexpr u32 ROOMS = 0x74c610;             // the table of the game: 24 kinds
Reverb reverbs[2];
int reverb_now = 0;
i32 room_type[2] = {0, 0}, room_heard = 0;  // for sounds in space, for streams. 0: none

void levels(const Voice &v, float &l, float &r, float &soft, float &echo) {
    l = v.left; r = v.right; soft = 0; echo = v.echo * (l + r) / 2;
    if (!v.spatial) return;
    Vector to = v.position - listener.position;
    float d = std::sqrt(dot(to, to)), low_end = std::max(v.nearest, 0.01f), g = v.volume, near_by = 1;
    if (d > low_end) near_by = low_end / (low_end + rolloff * (d - low_end));
    const float edge = v.farthest > low_end ? std::clamp((v.farthest - d) / (0.1f * v.farthest), 0.f, 1.f) : 1;     // silent from there on
    echo = v.echo * g * edge * std::sqrt(near_by);      // it fills the room: it falls less than the sound itself
    g *= near_by * edge;
    Vector side = cross(listener.up, listener.front);
    float n = std::sqrt(dot(side, side)) * d, pan = n > 1e-4f ? dot(side, to) / n : 0;
    pan *= std::min(1.f, d) * 0.9f;
    soft = std::clamp(v.hidden, 0.f, 1.f);
    g *= 1 - 0.6f * soft;
    l = g * std::sqrt((1 - pan) / 2) * 1.2f; r = g * std::sqrt((1 + pan) / 2) * 1.2f;
}

void mix(Voice &v, float *out, float *send, int count) {
    float l, r, soft, echo;
    levels(v, l, r, soft, echo);
    if (!room_heard) echo = 0;
    if (v.fresh) { v.now_echo = echo; v.now_left = l; v.now_right = r; v.low[0] = v.low[1] = 0; v.fresh = false; }
    const float dl = (l - v.now_left) / float(count), dr = (r - v.now_right) / float(count), de = (echo - v.now_echo) / float(count);
    const float keep = soft * 0.8f;
    Sound &s = v.sound;
    for (int i = 0; i < count; i++) {
        long frames = long(s.pcm.size()) / s.channels, at = long(v.place);
        if (at + 3 >= frames && v.mp3) {
            long old = std::min(std::max(at - 1, 0l), frames);      // what was already heard, but one for the curve
            s.pcm.erase(s.pcm.begin(), s.pcm.begin() + old * s.channels);
            v.place -= double(old);
            while (long(s.pcm.size()) / s.channels <= long(v.place) + 3 && v.mp3->next(s)) {}
            frames = long(s.pcm.size()) / s.channels; at = long(v.place);
        }
        if (v.feed && !frames) { v.place += double(s.rate) / RATE; continue; }
        if (at >= frames && !v.feed) {
            if (!frames && !v.mp3) { v.status = DONE; break; }
            if (v.loops == 1) { v.status = DONE; break; }
            if (v.loops > 1) v.loops--;
            double over = v.place - double(frames);
            v.rewind();
            if (v.mp3) { if (!v.mp3->next(s)) { v.status = DONE; break; } }
            else v.place = std::min(over, double(frames - 1));
            frames = long(s.pcm.size()) / s.channels; at = long(v.place);
        }
        const float t = float(v.place - double(at));
        float value[2] = {0, 0};
        for (int c = 0; c < s.channels; c++) {
            auto sample = [&](long n) {
                if (n >= frames) { if (v.loops != 1 && !v.mp3) n -= frames; else return 0.f; }
                return float(s.pcm[size_t(std::clamp(n, 0l, frames - 1) * s.channels + c)]) / 32768.f;
            };
            float a = sample(at - 1), b = sample(at), e = sample(at + 1), f = sample(at + 2);     // a cubic through four samples
            float x = b + 0.5f * t * (e - a + t * (2 * a - 5 * b + 4 * e - f + t * (3 * (b - e) + f - a)));
            v.low[c] = x + keep * (v.low[c] - x);
            value[c] = v.low[c];
        }
        if (s.channels == 1) value[1] = value[0];
        v.now_left += dl; v.now_right += dr; v.now_echo += de;
        out[2 * i] += value[0] * v.now_left;
        out[2 * i + 1] += value[1] * v.now_right;
        send[i] += (value[0] + value[1]) * 0.5f * v.now_echo;
        v.place += double(v.rate ? v.rate : s.rate) / RATE;
    }
}

void room_check() {
    const i32 want = room_type[0] ? room_type[0] : room_type[1];
    if (want == room_heard) return;
    reverb_now ^= 1;
    if (want) reverbs[reverb_now].set(at<Room>(ROOMS)[want]);
    room_heard = want;
}

void SDLCALL play(void *, u8 *bytes, int size) {
    float *out = reinterpret_cast<float *>(bytes);
    int count = size / 8;
    std::memset(out, 0, size_t(size));
    std::lock_guard<std::mutex> l(lock);
    static std::vector<float> send, none;
    send.assign(size_t(count), 0); none.assign(size_t(count), 0);
    room_check();
    for (auto &v : voices) if (v.second->status == PLAYING) mix(*v.second, out, send.data(), count);
    for (int i = 0; i < 2; i++) if (i == reverb_now ? room_heard : !reverbs[i].silent()) reverbs[i].run(i == reverb_now ? send.data() : none.data(), out, count);
    for (int i = 0; i < 2 * count; i++) {       // loud passages are rounded, not cut
        float x = std::fabs(out[i]);
        if (x > 0.8f) out[i] = std::copysign(0.8f + 0.2f * std::tanh((x - 0.8f) / 0.2f), out[i]);
    }
}

u32 voice_new(std::unique_ptr<Voice> v) { std::lock_guard<std::mutex> l(lock); u32 id = next_voice += 0x10; voices[id] = std::move(v); return id; }
template <class F> auto with(u32 id, F f) -> decltype(f(std::declval<Voice &>())) {
    using R = decltype(f(std::declval<Voice &>()));
    std::lock_guard<std::mutex> l(lock);
    auto i = voices.find(id);
    if (i != voices.end()) return f(*i->second);
    if constexpr (!std::is_void_v<R>) return R();
}
u32 voice_free(u32 id) { std::unique_ptr<Voice> v; std::lock_guard<std::mutex> l(lock); auto i = voices.find(id); if (i != voices.end()) { v = std::move(i->second); voices.erase(i); } return 0; }

u32 wave_out(const Sound &s, u32 *address, u32 *size) {     // a whole WAV file in memory of the program
    u32 bytes = u32(s.pcm.size() * 2), p = guest_alloc(bytes + 44);
    if (!p) return 0;
    u32 head[11] = {0x46464952, bytes + 36, 0x45564157, 0x20746d66, 16, 1u | u32(s.channels) << 16, u32(s.rate), u32(s.rate * s.channels * 2),
                    u32(s.channels * 2) | 16u << 16, 0x61746164, bytes};
    std::memcpy(at(p), head, 44);
    std::memcpy(at(p + 44), s.pcm.data(), bytes);
    *address = p;
    if (size) *size = bytes + 44;
    return 1;
}
}

// ---- The library as a whole
static u32 ail_quick_startup(u32, u32, u32, u32, u32) {
    if (device) return 1;
    SDL_AudioSpec want{}, have{};
    want.freq = RATE; want.format = AUDIO_F32SYS; want.channels = 2; want.samples = 1024; want.callback = play;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) || !(device = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0))) { note("no sound: %s", SDL_GetError()); return 0; }
    note("sound through %s", SDL_GetCurrentAudioDriver());
    SDL_PauseAudioDevice(device, 0);
    return 1;
}
static void ail_quick_shutdown() {
    if (device) SDL_CloseAudioDevice(device);
    device = 0;
    std::lock_guard<std::mutex> l(lock);
    voices.clear();
}
static void ail_quick_handles(u32 *digital, u32 *midi, u32 *dls) { if (digital) *digital = device ? 0x4ff0 : 0; if (midi) *midi = 0; if (dls) *dls = 0; }
static u32 ail_set_redist_directory(const char *) { return 0; }
static u32 ail_set_preference(u32, u32) { return 0; }

// ---- Data
struct SoundInfo { u32 format, data, size, rate, bits, channels, samples, block, first; };
static u32 ail_WAV_info(const u8 *p, SoundInfo *info) {
    Wave w;
    if (!p || !parse_wave(p, riff_size(p), w)) return 0;
    u32 per_block = w.bits && w.channels && w.block > 4 * w.channels ? (w.block - 4 * w.channels) * 8 / (w.bits * w.channels) + 1 : 0;
    u32 samples = w.format == 0x11 ? (w.block ? w.size / w.block * per_block : 0) : w.bits ? w.size * 8 / (w.bits * w.channels) : 0;
    *info = {w.format, low(p + w.data), w.size, w.rate, w.bits, w.channels, samples, w.block, low(p + w.data)};
    return 1;
}
static u32 ail_decompress_ADPCM(const SoundInfo *i, u32 *out, u32 *size) {
    Sound s;
    s.channels = int(i->channels); s.rate = int(i->rate);
    if (i->channels < 1 || i->channels > 2) return 0;
    s.pcm = decode_ima(at<u8>(i->data), i->size, i->channels, i->block);
    return wave_out(s, out, size);
}
static u32 ail_decompress_ASI(const u8 *p, u32 n, const char *kind, u32 *out, u32 *size, u32) {
    Mp3 m;
    m.data.assign(p, p + n);
    if (!m.open()) { note("cannot decode sound of kind %s", kind); return 0; }
    Sound s;
    while (m.next(s)) {}
    return wave_out(s, out, size);
}
static void ail_mem_free_lock(u32 p) { guest_free(p); }

// ---- Effects, flat and in space
static u32 ail_allocate_sample_handle(u32) { return voice_new(std::make_unique<Voice>()); }
static u32 ail_allocate_3D_sample_handle(u32) { auto v = std::make_unique<Voice>(); v->spatial = true; return voice_new(std::move(v)); }
static void ail_release(u32 h) { voice_free(h); }
static void ail_init_sample(u32 h) { with(h, [](Voice &v) { v.~Voice(); new (&v) Voice; }); }
static u32 set_file(u32 h, const u8 *p) {
    Sound s;
    bool good = p && decode_wave(p, riff_size(p), s);
    if (!good) note("sound in an unknown format");
    return with(h, [&](Voice &v) { v.sound = std::move(s); v.mp3 = nullptr; v.place = 0; v.rate = 0; v.loops = 1; v.status = DONE; v.fresh = true; return u32(good); });
}
static u32 ail_set_sample_file(u32 h, const u8 *p, i32) { return set_file(h, p); }
static u32 ail_set_3D_sample_file(u32 h, const u8 *p) { return set_file(h, p); }
static void ail_resume(u32 h) { with(h, [](Voice &v) { v.status = PLAYING; v.fresh = true; }); }
static void ail_stop(u32 h) { with(h, [](Voice &v) { if (v.status == PLAYING) v.status = STOPPED; }); }
static void ail_end(u32 h) { with(h, [](Voice &v) { v.status = DONE; }); }
static u32 ail_status(u32 h) { return with(h, [](Voice &v) { return u32(v.status); }); }
static void ail_set_loop_count(u32 h, i32 n) { with(h, [&](Voice &v) { v.loops = n < 0 ? 1 : n; }); }
static void ail_set_playback_rate(u32 h, i32 n) { with(h, [&](Voice &v) { v.rate = n > 0 ? n : 0; }); }
static u32 ail_position(u32 h) { return with(h, [](Voice &v) { return u32(v.place) * v.sound.frame_bytes; }); }
static void ail_set_position(u32 h, u32 n) {
    with(h, [&](Voice &v) { v.place = std::min(double(n / v.sound.frame_bytes), double(v.sound.pcm.size() / size_t(v.sound.channels))); });
}
static void ail_set_volume_levels(u32 h, float l, float r) { with(h, [&](Voice &v) { v.left = l; v.right = r; }); }
static void ail_set_3D_sample_volume(u32 h, float n) { with(h, [&](Voice &v) { v.volume = n; }); }
static void ail_set_3D_sample_distances(u32 h, float a, float b) { with(h, [&](Voice &v) { v.farthest = std::max(a, b); v.nearest = std::min(a, b); }); }
static void ail_set_3D_sample_obstruction(u32 h, float n) { with(h, [&](Voice &v) { v.hidden = n; }); }
static void ail_set_3D_sample_effects_level(u32 h, float n) { with(h, [&](Voice &v) { v.echo = std::clamp(n, 0.f, 1.f); }); }

// ---- The provider of 3D sound and the listener. Their numbers stay clear of those of the voices.
static u32 ail_enumerate_3D_providers(u32 *next, u32 *provider, u32 *name) {
    // Two names from soundprovider.2da: the plain one, which the game always accepts, and the one for which it asks for the echo of rooms
    static const char *const names[] = {"Miles Fast 2D Positional Audio", "Creative Labs EAX 3 (TM)"};
    static u32 text[2];
    const u32 i = *next;
    if (i >= 2) return 0;
    if (!text[i]) { const size_t n = std::strlen(names[i]) + 1; text[i] = guest_alloc(u32(n)); std::memcpy(at(text[i]), names[i], n); }
    *next = *provider = i + 1; *name = text[i];
    return 1;
}
static u32 provider_now;
static u32 ail_open_3D_provider(u32 p) { provider_now = p; note("sound in space: %s", p == 2 ? "with the echo of rooms" : "without echo"); return 0; }
static void ail_close_3D_provider(u32) {}
static u32 ail_open_3D_listener(u32) { return 2; }
static void ail_close_3D_listener(u32) {}
static void ail_set_3D_position(u32 h, float x, float y, float z) {
    if (h == 2) { std::lock_guard<std::mutex> l(lock); listener.position = {x, y, z}; }
    else with(h, [&](Voice &v) { v.position = {x, y, z}; });
}
static void ail_set_3D_orientation(u32 h, float x, float y, float z, float ux, float uy, float uz) {
    if (h != 2) return;
    std::lock_guard<std::mutex> l(lock);
    listener.front = {x, y, z}; listener.up = {ux, uy, uz};
}
static void ail_set_3D_rolloff_factor(u32, float n) { std::lock_guard<std::mutex> l(lock); rolloff = n; }
static void ail_set_3D_provider_preference(u32, const char *, u32) {}
static void set_room(int which, i32 type) {
    if (type < 0 || type > 22) type = 0;
    std::lock_guard<std::mutex> l(lock);
    if (room_type[which] != type) note("room for %s: %d", which ? "streams" : "sounds", type);
    room_type[which] = type;
}
static void ail_set_3D_room_type(u32, i32 type) { set_room(0, provider_now == 2 ? type : 0); }
static void ail_set_digital_master_room_type(u32, i32 type) { set_room(1, type); }
static i32 ail_3D_room_type(u32) { if (provider_now != 2) return -1; std::lock_guard<std::mutex> l(lock); return room_type[0]; }

// ---- Streams: music, voices and long sounds. The name is a path, or an open file as \\\\handle,size (the game writes four backslashes)
static u32 ail_open_stream(u32, const char *name, i32) {
    std::vector<u8> data;
    u32 handle = 0, size = 0;
    if (name[0] == '\\' && sscanf(name + strspn(name, "\\"), "%u,%u", &handle, &size) == 2) data = handle_read(handle, size);
    else if (FILE *f = fopen(host_path(name).c_str(), "rb")) {
        fseek(f, 0, SEEK_END); data.resize(size_t(std::max(0l, ftell(f)))); rewind(f);
        data.resize(fread(data.data(), 1, data.size(), f)); fclose(f);
    }
    if (data.empty()) { note("no stream %s", name); return 0; }
    const size_t trick = 0x1d6;         // many files begin with bytes that look like MP3, and hold a WAV after them
    if (data.size() > trick + 12 && data[0] == 0xff && !std::memcmp(&data[trick], "RIFF", 4)) data.erase(data.begin(), data.begin() + trick);
    auto v = std::make_unique<Voice>();
    if (find_mp3(data) >= 0) {
        v->mp3 = std::make_unique<Mp3>(); v->mp3->data = std::move(data);
        if (!v->mp3->open()) { note("stream %s is not MP3", name); return 0; }
        note("stream %s: %u ms", name, v->mp3->total_ms);
    } else if (!decode_wave(data.data(), data.size(), v->sound)) { note("stream %s is in an unknown format", name); return 0; }
    return voice_new(std::move(v));
}
static void ail_start_stream(u32 h) { with(h, [](Voice &v) { v.rewind(); v.status = PLAYING; v.fresh = true; }); }
static void ail_pause_stream(u32 h, u32 pause) {
    with(h, [&](Voice &v) { if (pause) { if (v.status == PLAYING) v.status = STOPPED; } else if (v.status == STOPPED || v.status == DONE) { v.status = PLAYING; v.fresh = true; } });
}
static u32 ail_stream_position(u32 h) { return with(h, [](Voice &v) { return v.mp3 ? u32(v.mp3->at - v.mp3->start) : u32(v.place) * v.sound.frame_bytes; }); }
static void ail_set_stream_position(u32 h, u32 n) {
    with(h, [&](Voice &v) {
        if (v.mp3) { v.mp3->seek(v.mp3->start + n); v.sound.pcm.clear(); v.place = 0; }
        else v.place = std::min(double(n / v.sound.frame_bytes), double(v.sound.pcm.size() / size_t(v.sound.channels)));
    });
}
static void ail_stream_ms_position(u32 h, u32 *total, u32 *now) {
    u32 t = 0, n = 0;
    with(h, [&](Voice &v) {
        if (v.mp3) { t = v.mp3->total_ms; size_t all = v.mp3->data.size() - v.mp3->start; n = all ? u32(double(v.mp3->at - v.mp3->start) / double(all) * t) : 0; }
        else { t = u32(v.sound.pcm.size() / size_t(v.sound.channels) * 1000 / size_t(v.sound.rate)); n = u32(v.place * 1000 / v.sound.rate); }
    });
    if (total) *total = t;
    if (now) *now = n;
}
static void ail_set_stream_volume_pan(u32 h, float n, float pan) {
    if (!(n > 0)) n = 0;        // beyond the reach of a sound the game takes a power of a negative number, and passes NaN
    ail_set_volume_levels(h, n * std::min(1.f, 2 * (1 - pan)), n * std::min(1.f, 2 * pan));
}
static void ail_set_stream_reverb_levels(u32 h, float, float wet) { with(h, [&](Voice &v) { v.echo = std::clamp(wet, 0.f, 1.f); }); }

u32 feed_open(int channels, int rate) {
    if (!device || channels < 1 || channels > 2 || rate < 1) return 0;
    auto v = std::make_unique<Voice>();
    v->feed = true; v->sound.channels = channels; v->sound.rate = rate; v->status = STOPPED;
    return voice_new(std::move(v));
}
void feed_push(u32 h, const float *samples, size_t frames) {
    with(h, [&](Voice &v) {
        auto &pcm = v.sound.pcm;
        const size_t channels = size_t(v.sound.channels), heard = std::min(pcm.size() / channels, size_t(std::max(v.place - 1, 0.)));
        pcm.erase(pcm.begin(), pcm.begin() + std::ptrdiff_t(heard * channels));
        v.place -= double(heard);
        for (size_t i = 0; i < frames * channels; i++) pcm.push_back(i16(std::lrint(std::clamp(samples[i], -1.f, 1.f) * 32767)));
    });
}
void feed_play(u32 h, bool on) { with(h, [&](Voice &v) { v.status = on ? PLAYING : STOPPED; }); }
void feed_volume(u32 h, float volume) { ail_set_volume_levels(h, volume, volume); }
void feed_close(u32 h) { voice_free(h); }

#define AIL(name, bytes) Import{"_AIL_" #name "@" #bytes, stdcall<ail_##name>}
#define AS(name, bytes, function) Import{"_AIL_" #name "@" #bytes, stdcall<function>}
static const Import list[] = {
    AIL(quick_startup, 20), AIL(quick_shutdown, 0), AIL(quick_handles, 12), AIL(set_redist_directory, 4), AIL(set_preference, 8),
    AIL(WAV_info, 8), AIL(decompress_ADPCM, 12), AIL(decompress_ASI, 24), AIL(mem_free_lock, 4),
    AIL(allocate_sample_handle, 4), AIL(allocate_3D_sample_handle, 4), AS(release_sample_handle, 4, ail_release), AS(release_3D_sample_handle, 4, ail_release),
    AS(close_stream, 4, ail_release), AIL(init_sample, 4), AIL(set_sample_file, 12), AIL(set_3D_sample_file, 8),
    AS(resume_sample, 4, ail_resume), AS(resume_3D_sample, 4, ail_resume), AS(stop_sample, 4, ail_stop), AS(stop_3D_sample, 4, ail_stop),
    AS(end_sample, 4, ail_end), AS(end_3D_sample, 4, ail_end), AS(sample_status, 4, ail_status), AS(3D_sample_status, 4, ail_status), AS(stream_status, 4, ail_status),
    AS(set_sample_loop_count, 8, ail_set_loop_count), AS(set_3D_sample_loop_count, 8, ail_set_loop_count), AS(set_stream_loop_count, 8, ail_set_loop_count),
    AS(set_sample_playback_rate, 8, ail_set_playback_rate), AS(set_3D_sample_playback_rate, 8, ail_set_playback_rate),
    AS(sample_position, 4, ail_position), AS(3D_sample_offset, 4, ail_position), AS(set_sample_position, 8, ail_set_position), AS(set_3D_sample_offset, 8, ail_set_position),
    AS(set_sample_volume_levels, 12, ail_set_volume_levels), AS(set_stream_volume_levels, 12, ail_set_volume_levels),
    AIL(set_3D_sample_volume, 8), AIL(set_3D_sample_distances, 12), AIL(set_3D_sample_obstruction, 8), AIL(set_3D_sample_effects_level, 8),
    AIL(enumerate_3D_providers, 12), AIL(open_3D_provider, 4), AIL(close_3D_provider, 4), AIL(open_3D_listener, 4), AIL(close_3D_listener, 4),
    AIL(set_3D_position, 16), AIL(set_3D_orientation, 28), AIL(set_3D_rolloff_factor, 8), AIL(set_3D_provider_preference, 12),
    AIL(set_3D_room_type, 8), AIL(set_digital_master_room_type, 8), AIL(3D_room_type, 4),
    AIL(open_stream, 12), AIL(start_stream, 4), AIL(pause_stream, 8), AIL(stream_position, 4), AIL(set_stream_position, 8), AIL(stream_ms_position, 12),
    AIL(set_stream_volume_pan, 12), AIL(set_stream_reverb_levels, 12),
};
static Table table(list, std::size(list));
