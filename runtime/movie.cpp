// Movies: the functions of Bink that the game uses, on top of FFmpeg, SDL and our mixer.
// The game opens a window, then for each frame: decode, copy to a buffer, show the buffer, wait for the next.
#include "audio.hpp"
#include "curtain.hpp"
#include "files.hpp"
#include "window.hpp"
#include <SDL.h>
#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <vector>
#ifndef KOTOR_NO_MOVIES
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/pixdesc.h>
}

namespace {
// The beginning of the structures of Bink, as the program reads them
struct Bink { u32 width, height, frames, frame, last_frame, rate, rate_divisor, unused[6]; struct { i32 left, top, width, height; } rects[8]; };
static_assert(offsetof(Bink, rects) == 0x34);
struct Buffer { u32 width, height, window_width, window_height, surface, memory, pitch; };

struct Movie {
    AVFormatContext *file = nullptr;
    AVCodecContext *video = nullptr, *audio = nullptr;
    int video_index = -1, audio_index = -1;
    AVPacket *packet = av_packet_alloc();
    AVFrame *image = av_frame_alloc(), *samples = av_frame_alloc();
    u32 feed = 0;
    double seconds = 0;             // of one frame
    u64 start = 0, paused = 0;      // on the clock of SDL
    ~Movie() {
        if (feed) feed_close(feed);
        av_frame_free(&image); av_frame_free(&samples); av_packet_free(&packet);
        avcodec_free_context(&video); avcodec_free_context(&audio);
        avformat_close_input(&file);
    }
    bool open(const char *path) {
        if (avformat_open_input(&file, path, nullptr, nullptr) < 0) return false;
        for (unsigned i = 0; i < file->nb_streams; i++) {
            AVStream *s = file->streams[i];
            bool is_video = s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO;
            int &index = is_video ? video_index : audio_index;
            if ((!is_video && s->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) || index >= 0) continue;     // the first of each kind
            const AVCodec *codec = avcodec_find_decoder(s->codecpar->codec_id);
            AVCodecContext *&c = is_video ? video : audio;
            if (!codec || !(c = avcodec_alloc_context3(codec)) || avcodec_parameters_to_context(c, s->codecpar) < 0 || avcodec_open2(c, codec, nullptr) < 0) {
                avcodec_free_context(&c);
                continue;
            }
            index = int(i);
        }
        if (!video) return false;
        AVRational r = file->streams[video_index]->avg_frame_rate;
        if (r.num <= 0 || r.den <= 0) r = file->streams[video_index]->r_frame_rate;
        if (r.num <= 0 || r.den <= 0) return false;
        seconds = double(r.den) / r.num;
        if (audio) feed = feed_open(audio->ch_layout.nb_channels, audio->sample_rate);
        return true;
    }
    void hear() {
        if (!feed || avcodec_send_packet(audio, packet) < 0) return;
        std::vector<float> all;
        while (avcodec_receive_frame(audio, samples) >= 0) {
            const int channels = samples->ch_layout.nb_channels;
            const size_t n = size_t(samples->nb_samples);
            all.resize(n * size_t(channels));
            for (int c = 0; c < channels; c++)
                for (size_t i = 0; i < n; i++) {
                    float &out = all[i * size_t(channels) + size_t(c)];
                    if (samples->format == AV_SAMPLE_FMT_FLTP) out = reinterpret_cast<float *>(samples->extended_data[c])[i];
                    else if (samples->format == AV_SAMPLE_FMT_FLT) out = reinterpret_cast<float *>(samples->extended_data[0])[i * size_t(channels) + size_t(c)];
                }
            feed_push(feed, all.data(), n);
        }
    }
    bool next() {                   // the sound of a frame comes before its image
        while (av_read_frame(file, packet) >= 0) {
            bool seen = false;
            if (packet->stream_index == audio_index) hear();
            else if (packet->stream_index == video_index && avcodec_send_packet(video, packet) >= 0) seen = avcodec_receive_frame(video, image) >= 0;
            bool ours = packet->stream_index == video_index;
            av_packet_unref(packet);
            if (ours) return seen;
        }
        return false;
    }
    void begin() { if (!start) { start = SDL_GetPerformanceCounter(); if (feed) feed_play(feed, true); } }
    bool by_game = false;
    void pause(bool on) {
        if (on == (paused != 0) || !start) return;
        if (on) paused = SDL_GetPerformanceCounter();
        else { start += SDL_GetPerformanceCounter() - paused; paused = 0; }
        if (feed) feed_play(feed, !on);
    }
    double time() const { return start ? double((paused ? paused : SDL_GetPerformanceCounter()) - start) / double(SDL_GetPerformanceFrequency()) : 0; }
};
std::map<u32, std::unique_ptr<Movie>> movies;
std::map<u32, u32> screens;            // the window of each buffer
u8 clip(float x) { return u8(std::clamp(int(x + 0.5f), 0, 255)); }

// 8-bit planes to 32-bit pixels, with the colours of standard-definition video
void convert(const AVFrame *f, u8 *out, u32 pitch, int rows) {
    const bool full = f->color_range == AVCOL_RANGE_JPEG;
    const float black = full ? 0 : 16, y_scale = full ? 1 : 255 / 219.f, c_scale = full ? 1 : 255 / 224.f;
    const int width = std::min(f->width, int(pitch / 4));
    int sx = 1, sy = 1;             // how much smaller the planes of the colours are
    av_pix_fmt_get_chroma_sub_sample(AVPixelFormat(f->format), &sx, &sy);
    for (int y = 0; y < std::min(f->height, rows); y++) {
        const u8 *py = f->data[0] + y * f->linesize[0], *pu = f->data[1] + (y >> sy) * f->linesize[1], *pv = f->data[2] + (y >> sy) * f->linesize[2];
        u8 *p = out + size_t(y) * pitch;
        for (int x = 0; x < width; x++, p += 4) {
            float l = (py[x] - black) * y_scale, u = (pu[x >> sx] - 128) * c_scale, v = (pv[x >> sx] - 128) * c_scale;
            p[0] = clip(l + 1.772f * u); p[1] = clip(l - 0.344136f * u - 0.714136f * v); p[2] = clip(l + 1.402f * v); p[3] = 255;
        }
    }
}

// The movie "legal" is a still picture of 640x480: our own (reforged/splash.jpg) is shown in its place, for as long.
struct Surface { void operator()(SDL_Surface *s) const { SDL_FreeSurface(s); } };
using Picture = std::unique_ptr<SDL_Surface, Surface>;
Picture splash, splash_shown;
u32 splash_movie = 0;
void splash_open(u32 h, std::string name) {
    for (char &c : name) c = char(tolower(u8(c)));
    if (name.size() < 9 || name.substr(name.size() - 9) != "legal.bik") return;
    Movie m;
    const std::string path = our_path("splash.jpg");
    if (path.empty() || !m.open(path.c_str()) || !m.next() || !m.image->data[2] || m.image->width > 8192 || m.image->height > 8192) { note("no picture for the start"); return; }
    splash.reset(SDL_CreateRGBSurfaceWithFormat(0, m.image->width, m.image->height, 32, SDL_PIXELFORMAT_XRGB8888));
    if (!splash) return;
    convert(m.image, static_cast<u8 *>(splash->pixels), u32(splash->pitch), splash->h);
    splash_movie = h;
}
void splash_close() { splash.reset(); splash_shown.reset(); splash_movie = 0; }
bool splash_draw(SDL_Surface *to) {
    if (!splash) return false;
    const double scale = std::min(double(to->w) / splash->w, double(to->h) / splash->h);
    const int w = std::max(1, int(splash->w * scale + 0.5)), h = std::max(1, int(splash->h * scale + 0.5));
    if (!splash_shown || splash_shown->w != w || splash_shown->h != h) {
        splash_shown.reset(SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_XRGB8888));
        if (!splash_shown || SDL_SoftStretchLinear(splash.get(), nullptr, splash_shown.get(), nullptr)) return false;
    }
    const Bink &b = *at<Bink>(splash_movie);
    const int light = std::clamp(int(std::min(b.frame, b.frames - b.frame)) * 17, 0, 255);      // from black and to black in half a second, as the movie
    SDL_SetSurfaceColorMod(splash_shown.get(), u8(light), u8(light), u8(light));
    SDL_Rect place{(to->w - w) / 2, (to->h - h) / 2, w, h};
    SDL_FillRect(to, nullptr, SDL_MapRGB(to->format, 0, 0, 0));
    SDL_BlitSurface(splash_shown.get(), nullptr, to, &place);
    return true;
}
}

static std::atomic<bool> held;
static u32 bink_open(const char *name, u32) {
    auto m = std::make_unique<Movie>();
    if (!m->open(host_path(name).c_str())) { note("no movie %s", name); return 0; }
    u32 h = guest_alloc(0x400);
    if (!h) return 0;
    Bink &b = *at<Bink>(h);
    const AVStream *s = m->file->streams[m->video_index];
    b.width = u32(m->video->width); b.height = u32(m->video->height);
    b.frames = u32(std::max<int64_t>(s->nb_frames ? s->nb_frames : s->duration, 1)); b.frame = 1;
    b.rate = u32(1000 / m->seconds + 0.5); b.rate_divisor = 1000;
    note("movie %s: %ux%u, %u frames, %.2f per second, %s", name, b.width, b.height, b.frames, 1 / m->seconds, m->audio ? m->audio->codec->name : "no sound");
    movies[h] = std::move(m);
    splash_open(h, name);
    return h;
}
static void bink_close(u32 h) { if (h == splash_movie) splash_close(); if (movies.erase(h)) guest_free(h); if (movies.empty()) held = false; }

static Movie *movie(u32 h) { auto i = movies.find(h); return i == movies.end() ? nullptr : i->second.get(); }
void movies_hold(bool on) { held = on; for (auto &[h, m] : movies) m->pause(on || m->by_game); }      // from the thread of the movie, which reads the events
static u32 bink_pause(u32 h, u32 on) { if (Movie *m = movie(h)) { m->by_game = on != 0; m->pause(on || held); } return on; }
static u32 bink_do_frame(u32 h) {
    if (Movie *m = movie(h)) { if (!m->next()) note("a frame of the movie is missing"); m->begin(); if (held) m->pause(true); }
    return 0;
}
static void bink_next_frame(u32 h) { if (movie(h)) { Bink &b = *at<Bink>(h); b.last_frame = b.frame; if (b.frame < b.frames) b.frame++; } }
static u32 bink_wait(u32 h) { if (held) input_poll();      // the game only sleeps and asks again
    Movie *m = movie(h); return m && (m->paused || m->time() < (at<Bink>(h)->frame - 1) * m->seconds); }
static void bink_set_volume(u32 h, u32, i32 volume) { if (Movie *m = movie(h)) if (m->feed) feed_volume(m->feed, float(std::clamp(volume, 0, 65536)) / 32768); }
static void bink_get_summary(u32, u32) {}               // the game does not read it
static u32 bink_get_rects(u32 h, u32) { Bink &b = *at<Bink>(h); b.rects[0] = {0, 0, i32(b.width), i32(b.height)}; return 1; }
static u32 bink_copy_to_buffer(u32 h, u8 *out, u32 pitch, u32 height, u32 x, u32 y, u32) {
    Movie *m = movie(h);
    if (m && m->image->width && x * 4 < pitch && y < height) convert(m->image, out + y * pitch + x * 4, pitch, int(height - y));
    return 0;
}
static u32 bink_set_sound_system(u32, u32) { return 1; }
static u32 bink_open_miles(u32) { return 1; }

static u32 bink_buffer_open(u32 window, u32 width, u32 height, u32) {
    if (!sdl_window_of(window) || !width || !height || width > 8192 || height > 8192) return 0;
    u32 h = guest_alloc(0x100), memory = guest_alloc(width * height * 4);
    if (!h || !memory) return 0;
    *at<Buffer>(h) = {width, height, width, height, 3, memory, width * 4};
    screens[h] = window;
    return h;
}
static void bink_buffer_close(u32 h) { if (screens.erase(h)) { guest_free(at<Buffer>(h)->memory); guest_free(h); } }
static u32 bink_buffer_lock(u32 h) { return screens.count(h); }
static u32 bink_buffer_unlock(u32 h) { return screens.count(h); }
static u32 bink_buffer_set_offset(u32 h, i32, i32) { return screens.count(h); }     // the place in the window is ours to choose
static u32 bink_buffer_set_scale(u32 h, u32, u32) { return screens.count(h); }
static void bink_buffer_check_position(u32, u32, u32) {}
static void bink_buffer_blit(u32 h, u32, u32) {         // as large as fits, in the middle, black around it
    auto i = screens.find(h);
    if (i == screens.end()) return;
    const Buffer &b = *at<Buffer>(h);
    VideoTurn turn;
    SDL_Window *window = sdl_window_of(i->second);
    SDL_Surface *to = window ? SDL_GetWindowSurface(window) : nullptr;
    if (!to) { note("cannot show the movie: %s", SDL_GetError()); return; }
    if (splash_draw(to)) { SDL_UpdateWindowSurface(window); curtain_open(window); return; }
    const double scale = std::min(double(to->w) / b.width, double(to->h) / b.height);
    const int w = std::max(1, int(b.width * scale + 0.5)), high = std::max(1, int(b.height * scale + 0.5));
    static std::unique_ptr<SDL_Surface, void (*)(SDL_Surface *)> scaled(nullptr, SDL_FreeSurface);
    SDL_Surface *from = SDL_CreateRGBSurfaceWithFormatFrom(at(b.memory), int(b.width), int(b.height), 32, int(b.pitch), SDL_PIXELFORMAT_XRGB8888), *shown = from;
    if (!from) return;
    if (w != int(b.width) || high != int(b.height)) {
        if (!scaled || scaled->w != w || scaled->h != high) scaled.reset(SDL_CreateRGBSurfaceWithFormat(0, w, high, 32, SDL_PIXELFORMAT_XRGB8888));
        if (scaled && !SDL_SoftStretchLinear(from, nullptr, scaled.get(), nullptr)) shown = scaled.get();
    }
    SDL_Rect place{(to->w - shown->w) / 2, (to->h - shown->h) / 2, shown->w, shown->h};
    SDL_FillRect(to, nullptr, SDL_MapRGB(to->format, 0, 0, 0));
    SDL_BlitSurface(shown, nullptr, to, &place);
    SDL_UpdateWindowSurface(window);
    curtain_open(window);
    SDL_FreeSurface(from);
}

static const Import list[] = {
    {"_BinkOpen@8", stdcall<bink_open>}, {"_BinkClose@4", stdcall<bink_close>}, {"_BinkPause@8", stdcall<bink_pause>}, {"_BinkDoFrame@4", stdcall<bink_do_frame>},
    {"_BinkNextFrame@4", stdcall<bink_next_frame>}, {"_BinkWait@4", stdcall<bink_wait>}, {"_BinkSetVolume@12", stdcall<bink_set_volume>},
    {"_BinkGetSummary@8", stdcall<bink_get_summary>}, {"_BinkGetRects@8", stdcall<bink_get_rects>}, {"_BinkCopyToBuffer@28", stdcall<bink_copy_to_buffer>},
    {"_BinkSetSoundSystem@8", stdcall<bink_set_sound_system>}, {"_BinkOpenMiles@4", stdcall<bink_open_miles>}, {"_BinkBufferOpen@16", stdcall<bink_buffer_open>},
    {"_BinkBufferClose@4", stdcall<bink_buffer_close>}, {"_BinkBufferLock@4", stdcall<bink_buffer_lock>}, {"_BinkBufferUnlock@4", stdcall<bink_buffer_unlock>},
    {"_BinkBufferSetOffset@12", stdcall<bink_buffer_set_offset>}, {"_BinkBufferSetScale@12", stdcall<bink_buffer_set_scale>},
    {"_BinkBufferCheckWinPos@12", stdcall<bink_buffer_check_position>}, {"_BinkBufferBlit@12", stdcall<bink_buffer_blit>},
};
static Table table(list, std::size(list));
#else
#include "window.hpp"
void movies_hold(bool) {}
#endif
