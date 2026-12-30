// The echo of rooms, from the parameters the game holds for EAX: first the reflections of the walls, then the tail.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

struct Room {       // as in the table of the game: EAXLISTENERPROPERTIES of EAX 3. Levels in hundredths of dB, times in seconds
    uint32_t environment;
    float size, diffusion;
    int32_t level, level_hf, level_lf;
    float decay, decay_hf, decay_lf;
    int32_t reflections;
    float reflections_delay, reflections_pan[3];
    int32_t reverb;
    float reverb_delay, reverb_pan[3], echo_time, echo_depth, modulation_time, modulation_depth, air_absorption, hf_reference, lf_reference, rolloff;
    uint32_t flags;
};
static_assert(sizeof(Room) == 0x70);

class Reverb {
    static constexpr int RATE = 44100, LINES = 8;
    struct Delay {
        std::vector<float> data;
        size_t at = 0;
        void size(double seconds) { data.assign(size_t(std::max(1.0, seconds * RATE)), 0.f); at = 0; }
        float last() const { return data[at]; }                                 // the oldest one
        void push(float x) { data[at] = x; if (++at == data.size()) at = 0; }
        float before(size_t n) const { return data[(at + data.size() - 1 - std::min(n, data.size() - 1)) % data.size()]; }
    };
    struct Pass {               // spreads a click without colouring it
        Delay d; float g = 0;
        float operator()(float x) { float o = d.last(), v = x + g * o; d.push(v); return o - g * v; }
    };
    struct Soft { float keep = 0, was = 0; float operator()(float x) { return was = x + keep * (was - x); } };

    Delay before, line[LINES], echo;
    Pass spread[4];
    Soft entry, damp[LINES];
    float line_gain[LINES] = {}, early = 0, late = 0, echo_back = 0, echo_part = 0;
    size_t tap[2][4] = {}, late_tap = 0;

    static float level(double hundredths) { return hundredths <= -10000 ? 0.f : float(std::pow(10, hundredths / 2000)); }
    // of a filter with one pole that lets through `gain` at this frequency
    static float keep_for(double gain, double frequency) {
        const double g = std::clamp(gain * gain, 1e-4, 1.0), c = std::cos(2 * 3.14159265358979 * std::min(frequency, RATE * 0.45) / RATE);
        return g > 0.9999 ? 0.f : float((1 - g * c - std::sqrt(std::max(0.0, 2 * g * (1 - c) - g * g * (1 - c * c)))) / (1 - g));
    }

public:
    int quiet = 1 << 30;                        // for how many samples it has been silent
    bool silent() const { return quiet > RATE / 2; }

    void set(const Room &r) {
        const double decay = std::clamp<double>(r.decay, 0.1, 20), size = std::clamp(std::cbrt(double(r.size) / 7.5), 0.45, 1.5);
        double hf = std::clamp<double>(r.decay_hf, 0.1, 2);
        if (r.flags & 0x20 && r.air_absorption < 0) hf = std::clamp(-6000 / (r.air_absorption * 343.3 * decay), 0.1, hf);      // no longer than the air lets it
        entry = {keep_for(level(r.level_hf), r.hf_reference), 0};
        early = level(r.level) * level(r.reflections); late = level(r.level) * level(r.reverb);
        // The reflections: four for each ear, not at the same moments
        static const double when[2][4] = {{0, 0.0077, 0.0133, 0.0221}, {0.0011, 0.0059, 0.0157, 0.0197}};
        for (int c = 0; c < 2; c++) for (int i = 0; i < 4; i++) tap[c][i] = size_t((r.reflections_delay + when[c][i] * size) * RATE);
        late_tap = size_t((r.reflections_delay + r.reverb_delay) * RATE);
        before.size(r.reflections_delay + std::max(0.03 * size, double(r.reverb_delay)) + 0.01);
        static const double small[4] = {0.0047, 0.0036, 0.0127, 0.0093};
        for (int i = 0; i < 4; i++) { spread[i].d.size(small[i] * size); spread[i].g = 0.62f * std::clamp(r.diffusion, 0.f, 1.f); }
        // The tail: eight lines that feed each other, each losing 60 dB in the time of decay
        static const double length[LINES] = {0.0297, 0.0353, 0.0411, 0.0473, 0.0539, 0.0617, 0.0683, 0.0761};
        double kept = 0;
        for (int i = 0; i < LINES; i++) {
            const double t = length[i] * size, g = std::pow(10, -3 * t / decay), high = std::pow(10, -3 * t / (decay * hf));
            line[i].size(t); line_gain[i] = float(g); damp[i] = {keep_for(std::min(1.0, high / g), r.hf_reference), 0};
            kept += g * g / LINES;
        }
        late *= float(std::sqrt(1 - kept));     // so that its strength does not depend on how long it is
        const double time = std::clamp<double>(r.echo_time, 0.075, 0.25);
        echo.size(time);
        echo_part = std::clamp(r.echo_depth, 0.f, 1.f); echo_back = float(std::pow(10, -3 * time / decay)) * echo_part;
        quiet = 1 << 30;
    }

    void run(const float *in, float *out, int count) {      // one channel to two, added
        float loud = 0;
        for (int n = 0; n < count; n++) {
            before.push(entry(in[n]) + 1e-20f);
            float side[2] = {};
            for (int c = 0; c < 2; c++) for (int i = 0; i < 4; i++) side[c] += before.before(tap[c][i]) * (i & 1 ? -0.5f : 0.5f) * early;
            float x = before.before(late_tap);
            const float again = echo.last();
            echo.push(x + again * echo_back);
            x += again * echo_part;
            for (Pass &p : spread) x = p(x);
            float v[LINES], sum = 0;
            for (int i = 0; i < LINES; i++) { v[i] = damp[i](line[i].last()) * line_gain[i]; sum += v[i]; }
            for (int i = 0; i < LINES; i++) {
                side[i & 1] += v[i] * (i & 2 ? -late : late);
                line[i].push(v[i] - sum * (2.f / LINES) + (i & 4 ? -x : x) * 0.35355f);
            }
            out[2 * n] += side[0]; out[2 * n + 1] += side[1];
            loud = std::max({loud, std::fabs(side[0]), std::fabs(side[1]), std::fabs(in[n])});
        }
        if (loud > 3e-5f) quiet = 0; else if (quiet < 1 << 29) quiet += count;
    }
};
