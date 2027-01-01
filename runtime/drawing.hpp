// What our pictures are drawn with: shapes known by the distance from their edge, so they are sharp at every size
#pragma once
#include "guest.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

struct Color { float r, g, b, a = 1; };
constexpr Color DARK{0.02f, 0.03f, 0.05f, 0.80f}, BLUE{0.25f, 0.68f, 1.0f}, DIM{0.16f, 0.42f, 0.66f}, RED{1.0f, 0.27f, 0.22f}, GLOW{0.10f, 0.30f, 0.48f, 0.85f}, EMBER{0.42f, 0.09f, 0.08f, 0.85f}, WHITE{0.93f, 0.97f, 1.0f};
struct Point { float x, y; };

// ---- Shapes: how far a point is from their edge, less than zero inside
inline float box(Point p, float x, float y, float w, float h, float r) {
    const float a = std::abs(p.x - x - w / 2) - w / 2 + r, b = std::abs(p.y - y - h / 2) - h / 2 + r;
    return std::hypot(std::max(a, 0.f), std::max(b, 0.f)) + std::min(std::max(a, b), 0.f) - r;
}
inline float circle(Point p, float x, float y, float r) { return std::hypot(p.x - x, p.y - y) - r; }
inline float line(Point p, Point a, Point b, float half) {
    const float dx = b.x - a.x, dy = b.y - a.y, t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy), 0.f, 1.f);
    return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy) - half;
}
inline float polygon(Point p, const std::vector<Point> &v) {
    float d = 1e9f; bool in = false;
    for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++) {
        d = std::min(d, line(p, v[i], v[j], 0));
        if ((v[i].y > p.y) != (v[j].y > p.y) && p.x < (v[j].x - v[i].x) * (p.y - v[i].y) / (v[j].y - v[i].y) + v[i].x) in = !in;
    }
    return in ? -d : d;
}
inline float ring(float d, float half) { return std::abs(d) - half; }

struct Picture {
    float scale; int w, h; std::vector<float> c;        // colour, multiplied by its alpha
    Picture(float width, float height, float s) : scale(s), w(std::max(int(std::lround(width * s)), 1)), h(std::max(int(std::lround(height * s)), 1)), c(size_t(w) * h * 4) {}
    template <class F> void shape(Color k, F distance) {
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            const float cover = std::clamp(0.5f - distance(Point{(float(x) + 0.5f) / scale, (float(y) + 0.5f) / scale}) * scale, 0.f, 1.f) * k.a;
            if (cover <= 0) continue;
            float *p = &c[(size_t(y) * w + x) * 4];
            const float in[4] = {k.r, k.g, k.b, 1};
            for (int i = 0; i < 4; i++) p[i] = in[i] * cover + p[i] * (1 - cover);
        }
    }
    void cut(float (*distance)(Point)) {
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            const float rest = 1 - std::clamp(0.5f - distance(Point{(float(x) + 0.5f) / scale, (float(y) + 0.5f) / scale}) * scale, 0.f, 1.f);
            for (int i = 0; i < 4; i++) c[(size_t(y) * w + x) * 4 + i] *= rest;
        }
    }
    void frame(Color fill, Color edge, float width, float height, float round, float thick = 1.4f) {
        const float in = thick / 2 + 0.3f;
        shape(fill, [&](Point p) { return box(p, in, in, width - 2 * in, height - 2 * in, round); });
        shape(edge, [&](Point p) { return ring(box(p, in, in, width - 2 * in, height - 2 * in, round), thick / 2); });
    }
    void save(const std::string &folder, const char *name, bool light = false) const {       // light is added to what is behind
        FILE *f = fopen((folder + "/" + name + ".tga").c_str(), "wb");
        if (!f) { note("cannot write %s in %s", name, folder.c_str()); return; }
        u8 head[18] = {0, 0, 2};
        head[12] = u8(w); head[13] = u8(w >> 8); head[14] = u8(h); head[15] = u8(h >> 8); head[16] = 32; head[17] = 8;
        std::vector<u8> out(size_t(w) * h * 4);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {       // from the lowest row
            const float *p = &c[(size_t(y) * w + x) * 4];
            u8 *o = &out[(size_t(h - 1 - y) * w + x) * 4];
            const float a = p[3];
            for (int i = 0; i < 3; i++) o[2 - i] = u8(std::clamp(light ? p[i] : a > 0 ? p[i] / a : 0.f, 0.f, 1.f) * 255 + 0.5f);
            o[3] = u8(std::clamp(a, 0.f, 1.f) * 255 + 0.5f);
        }
        fwrite(head, 1, sizeof head, f); fwrite(out.data(), 1, out.size(), f); fclose(f);
        // Shown pixel for pixel, so with no smaller copies of it
        if ((f = fopen((folder + "/" + name + ".txi").c_str(), "wb"))) { if (light) fputs("blending additive\r\n", f); fputs("mipmap 0\r\ndownsamplemax 0\r\ndownsamplemin 0\r\ncompresstexture 0\r\n", f); fclose(f); }
    }
};

// ---- Icons, on a field of 24 by 24
using Icon = float (*)(Point);
extern const Icon menu_icons[8];             // equipment, inventory, character, abilities, messages, quests, map, options
inline void draw_icon(Picture &i, Icon icon, Color k, float x, float y, float size) { i.shape(k, [&](Point p) { return icon({(p.x - x) * 24 / size, (p.y - y) * 24 / size}) * size / 24; }); }
inline Color faint(Color c, float a) { c.a = a; return c; }

constexpr float CYRILLIC_SIZE = 0.93f;         // of the font with the Cyrillic letters, to have capitals as high as in the usual one
// Letters for the game, under this name and with lines this high
void draw_font(const std::string &folder, const char *name, float height, int line, float scale);
