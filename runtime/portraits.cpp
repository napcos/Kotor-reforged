// The faces in the boxes of the interface. Those of the game are small paintings: here they are pictures of the characters
// themselves, drawn from the models and the textures of the player's game, with a light of our own. This is done at the first
// start, on the processor; the pictures are kept until the files that they come from change.
#include "files.hpp"
#include "gff.hpp"
#include "menus.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace {
constexpr int SIZE = 256, MORE = 2, WIDE = SIZE * MORE, SHADE = 512, STYLE = 1;      // raise STYLE when the pictures change
enum { MODEL = 2002, VERTICES = 3008, TABLE = 2017, TEXTURE = 3007, TGA = 3 };

struct V { float x = 0, y = 0, z = 0; };
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float k) { return {a.x * k, a.y * k, a.z * k}; }
V operator*(V a, V b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V unit(V a) { const float l = std::sqrt(dot(a, a)); return l > 1e-9f ? a * (1 / l) : V{0, 0, 1}; }
struct Turn { float w = 1; V v; };
V turned(const Turn &q, V p) { const V t = cross(q.v, p) * 2; return p + t * q.w + cross(q.v, t); }
Turn operator*(const Turn &a, const Turn &b) { return {a.w * b.w - dot(a.v, b.v), b.v * a.w + a.v * b.w + cross(a.v, b.v)}; }
struct Place { V at; Turn turn; V operator()(V p) const { return at + turned(turn, p); } };

std::string low(std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
template <class T> T read(const std::string &d, size_t p) { T v{}; if (p + sizeof v <= d.size()) std::memcpy(&v, d.data() + p, sizeof v); return v; }
std::string letters(const std::string &d, size_t p, size_t n) { if (p >= d.size()) return ""; std::string s = d.substr(p, n); s.resize(std::strlen(s.c_str())); return s; }

// ---- Pictures on the models
struct Skin { int w = 0, h = 0; bool shiny = false, holes = false; std::vector<u8> c; };       // four bytes, the lowest row first; shiny: the last tells how much of what is around is seen
void block(const u8 *b, bool five, u8 *out, int w, int h, int x0, int y0) {
    u8 alpha[8] = {255, 255, 255, 255, 255, 255, 255, 255}; u64 which = 0;
    if (five) {
        alpha[0] = b[0]; alpha[1] = b[1];
        for (int i = 2; i < 8; i++) alpha[i] = u8(b[0] > b[1] ? ((8 - i) * b[0] + (i - 1) * b[1]) / 7 : i < 6 ? ((6 - i) * b[0] + (i - 1) * b[1]) / 5 : i == 6 ? 0 : 255);
        for (int i = 0; i < 6; i++) which |= u64(b[2 + i]) << (8 * i);
        b += 8;
    }
    const u32 a = b[0] | b[1] << 8, c = b[2] | b[3] << 8, bits = u32(b[4]) | u32(b[5]) << 8 | u32(b[6]) << 16 | u32(b[7]) << 24;
    int k[4][4];
    for (int i = 0; i < 2; i++) { const u32 v = i ? c : a; k[i][0] = int((v >> 11) * 255 / 31); k[i][1] = int((v >> 5 & 63) * 255 / 63); k[i][2] = int((v & 31) * 255 / 31); k[i][3] = 255; }
    for (int i = 0; i < 4; i++) { const bool four = five || a > c; k[2][i] = four ? (2 * k[0][i] + k[1][i]) / 3 : (k[0][i] + k[1][i]) / 2; k[3][i] = four ? (k[0][i] + 2 * k[1][i]) / 3 : 0; }
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
        if (x0 + x >= w || y0 + y >= h) continue;
        u8 *o = out + (size_t(y0 + y) * w + x0 + x) * 4; const int n = y * 4 + x; const int *e = k[bits >> (2 * n) & 3];
        for (int i = 0; i < 3; i++) o[i] = u8(e[i]);
        o[3] = five ? alpha[which >> (3 * n) & 7] : u8(e[3]);
    }
}
bool from_tpc(const std::string &d, Skin &s) {
    const u32 packed = read<u32>(d, 0), code = read<u8>(d, 12), kind = !packed && code == 2 ? 3 : code, levels = read<u8>(d, 13);
    s.w = read<u16>(d, 8); s.h = read<u16>(d, 10);
    if (s.w < 4 || s.h < 4 || s.w > 8192 || s.h > 8192) return false;
    const bool five = kind == 4;
    auto bytes = [&](int w, int h) { return packed ? size_t(std::max(w, 4) + 3) / 4 * (size_t(std::max(h, 4) + 3) / 4) * (five ? 16 : 8) : size_t(w) * h * kind; };
    if (d.size() < 128 + bytes(s.w, s.h) || (!packed && kind != 1 && kind != 3 && kind != 4)) return false;
    const u8 *p = reinterpret_cast<const u8 *>(d.data()) + 128;
    s.c.assign(size_t(s.w) * s.h * 4, 255);
    if (packed) for (int y = 0; y < s.h; y += 4) for (int x = 0; x < s.w; x += 4) block(p + (size_t(y / 4) * (size_t(s.w + 3) / 4) + size_t(x / 4)) * (five ? 16 : 8), five, s.c.data(), s.w, s.h, x, y);
    else for (size_t i = 0; i < size_t(s.w) * s.h; i++) for (u32 k = 0; k < 4; k++) if (kind == 1 ? k < 3 : k < kind) s.c[i * 4 + k] = p[kind == 1 ? i : i * kind + k];
    size_t end = 128;
    for (u32 i = 0; i < std::max(levels, 1u); i++) end += bytes(std::max(s.w >> i, 1), std::max(s.h >> i, 1));
    const std::string how = end < d.size() ? low(d.substr(end)) : "";
    s.shiny = how.find("envmaptexture") != std::string::npos || how.find("bumpyshinytexture") != std::string::npos;
    s.holes = !s.shiny && five;
    return true;
}
bool from_tga(const std::string &d, Skin &s) {
    const u8 *p = reinterpret_cast<const u8 *>(d.data());
    if (d.size() < 18 || (p[2] != 2 && p[2] != 10) || (p[16] != 24 && p[16] != 32)) return false;
    s.w = read<u16>(d, 12); s.h = read<u16>(d, 14); const int n = p[16] / 8; size_t q = 18u + p[0];
    if (!s.w || !s.h || s.w > 8192 || s.h > 8192) return false;
    s.c.assign(size_t(s.w) * s.h * 4, 255);
    const size_t all = size_t(s.w) * s.h;
    for (size_t i = 0; i < all;) {
        size_t many = all - i; bool same = false;
        if (p[2] == 10) { if (q >= d.size()) return false; same = p[q] & 128; many = std::min(many, size_t(p[q] & 127) + 1); q++; }
        for (size_t k = 0; k < many; k++, i++) {
            if (q + size_t(n) > d.size()) return false;
            const size_t row = p[17] & 32 ? size_t(s.h) - 1 - i / s.w : i / s.w; u8 *o = &s.c[(row * s.w + i % s.w) * 4];
            o[0] = p[q + 2]; o[1] = p[q + 1]; o[2] = p[q]; if (n == 4) o[3] = p[q + 3];
            if (!same) q += size_t(n);
        }
        if (same) q += size_t(n);
    }
    s.holes = n == 4;
    return true;
}
std::shared_ptr<Skin> skin(const std::string &name) {
    static std::mutex lock; static std::map<std::string, std::shared_ptr<Skin>> all;
    { std::lock_guard<std::mutex> l(lock); if (const auto i = all.find(name); i != all.end()) return i->second; }
    auto s = std::make_shared<Skin>();
    const std::string given = game_file(name, TGA);
    if (given.empty() || !from_tga(given, *s)) if (!from_tpc(game_file(name, TEXTURE), *s)) s = nullptr;
    std::lock_guard<std::mutex> l(lock);
    return all.emplace(name, s).first->second;
}
struct Texel { V c; float a; };
Texel look(const Skin &s, float u, float v) {
    u = (u - std::floor(u)) * float(s.w) - 0.5f; v = (v - std::floor(v)) * float(s.h) - 0.5f;
    const int x = int(std::floor(u)), y = int(std::floor(v)); const float fx = u - float(x), fy = v - float(y);
    float o[4] = {};
    for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
        const u8 *p = &s.c[(size_t((y + j + s.h) % s.h) * s.w + size_t((x + i + s.w) % s.w)) * 4]; const float k = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
        for (int n = 0; n < 4; n++) o[n] += float(p[n]) * k / 255;
    }
    return {{o[0], o[1], o[2]}, o[3]};
}

// ---- Models
struct Corner { V at, normal; float u, v; };
struct Piece { std::string skin; std::vector<Corner> corners; std::vector<std::array<u16, 3>> faces; };
struct Body { std::vector<Piece> pieces; std::map<std::string, V> places; std::map<std::string, std::pair<V, V>> room; };       // room: the box around a named part
bool load(const std::string &name, const Place &from, Body &out) {
    const std::string file = game_file(name, MODEL), points = game_file(name, VERTICES);
    if (file.size() < 220 || points.empty()) return false;
    const std::string d = file.substr(12);
    std::vector<std::string> names;
    for (u32 i = 0, n = read<u32>(d, 0xbc); i < n && i < 4096; i++) names.push_back(low(letters(d, read<u32>(d, read<u32>(d, 0xb8) + 4ull * i), 32)));
    int left = 4096;
    auto walk = [&](auto &again, u32 o, const Place &above) -> void {
        if (o + 80ull > d.size() || --left < 0) return;
        const u32 kind = read<u16>(d, o), number = read<u16>(d, o + 4);
        const Place here{above(read<V>(d, o + 16)), above.turn * read<Turn>(d, o + 28)};
        const std::string own = number < names.size() ? names[number] : "";
        out.places.emplace(own, here.at);
        if (kind & 0x20 && !(kind & 0x200)) {
            const u32 m = o + 80, step = read<u32>(d, m + 252), flags = read<u32>(d, m + 256), uv = read<u32>(d, m + 272), count = read<u16>(d, m + 304), at_ = read<u32>(d, m + 324), faces = read<u32>(d, m + 8), many = read<u32>(d, m + 12);
            const std::string tex = low(letters(d, m + 88, 32));
            if (read<u8>(d, m + 313) && !tex.empty() && tex != "null" && flags & 1 && flags & 2 && step && at_ + u64(step) * count <= points.size() && faces + 32ull * many <= d.size()) {
                Piece p; p.skin = tex;
                V a{1e9f, 1e9f, 1e9f}, b{-1e9f, -1e9f, -1e9f};
                for (u32 i = 0; i < count; i++) {
                    const size_t q = at_ + size_t(step) * i;
                    Corner c; c.at = here(read<V>(points, q + read<u32>(d, m + 260))); c.normal = unit(turned(here.turn, read<V>(points, q + read<u32>(d, m + 264))));
                    c.u = read<float>(points, q + uv); c.v = read<float>(points, q + uv + 4);
                    a = {std::min(a.x, c.at.x), std::min(a.y, c.at.y), std::min(a.z, c.at.z)}; b = {std::max(b.x, c.at.x), std::max(b.y, c.at.y), std::max(b.z, c.at.z)};
                    p.corners.push_back(c);
                }
                for (u32 i = 0; i < many; i++) { const auto f = read<std::array<u16, 3>>(d, faces + 32ull * i + 26); if (f[0] < count && f[1] < count && f[2] < count) p.faces.push_back(f); }
                out.room.emplace(own, std::make_pair(a, b));
                out.pieces.push_back(std::move(p));
            }
        }
        const u32 below = read<u32>(d, o + 44), n = read<u32>(d, o + 48);
        for (u32 i = 0; i < n && i < 256; i++) again(again, read<u32>(d, below + 4ull * i), here);
    };
    walk(walk, read<u32>(d, 40), from);
    return !out.pieces.empty();
}

// ---- Drawing
struct Eye { V from, right, up, ahead; float scale; bool flat; };       // flat: without perspective, for the shadow
V seen(const Eye &e, V p, int size) {           // x and y in pixels from the lower left corner, z how far
    const V d = p - e.from; const float z = dot(d, e.ahead), k = e.scale / (e.flat ? 1 : z) * float(size) / 2;
    return {float(size) / 2 + dot(d, e.right) * k, float(size) / 2 + dot(d, e.up) * k, z};
}
template <class F> void triangles(const Body &b, const Eye &e, int size, std::vector<float> &depth, F &&draw) {
    std::vector<V> on;
    for (const Piece &p : b.pieces) {
        on.clear();
        for (const Corner &c : p.corners) on.push_back(seen(e, c.at, size));
        for (const auto &f : p.faces) {
            const V &a = on[f[0]], &q = on[f[1]], &r = on[f[2]];
            if (!e.flat && (a.z < 0.05f || q.z < 0.05f || r.z < 0.05f)) continue;
            const float area = (q.x - a.x) * (r.y - a.y) - (q.y - a.y) * (r.x - a.x);
            if (std::abs(area) < 1e-6f || (!e.flat && area < 0)) continue;             // seen from behind
            const int x0 = std::max(int(std::min({a.x, q.x, r.x}) - 0.5f), 0), x1 = std::min(int(std::max({a.x, q.x, r.x}) + 0.5f), size - 1), y0 = std::max(int(std::min({a.y, q.y, r.y}) - 0.5f), 0), y1 = std::min(int(std::max({a.y, q.y, r.y}) + 0.5f), size - 1);
            for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
                const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                float k[3] = {((q.x - px) * (r.y - py) - (q.y - py) * (r.x - px)) / area, ((r.x - px) * (a.y - py) - (r.y - py) * (a.x - px)) / area, 0};
                k[2] = 1 - k[0] - k[1];
                if (k[0] < -1e-5f || k[1] < -1e-5f || k[2] < -1e-5f) continue;
                float z = k[0] * a.z + k[1] * q.z + k[2] * r.z;
                if (!e.flat) { z = 1 / (k[0] / a.z + k[1] / q.z + k[2] / r.z); k[0] *= z / a.z; k[1] *= z / q.z; k[2] *= z / r.z; }
                float &d = depth[size_t(y) * size + x];
                if (z < d && draw(p, f, k, x, y)) d = z;
            }
        }
    }
}
Eye eye(V from, V to, float scale, bool flat) { Eye e{from, {}, {}, unit(to - from), scale, flat}; e.right = unit(cross(e.ahead, {0, 0, 1})); e.up = cross(e.right, e.ahead); return e; }
V linear(V c) { return {std::pow(c.x, 2.2f), std::pow(c.y, 2.2f), std::pow(c.z, 2.2f)}; }

// What is around, in what shines: light above, a bright window on a side
V around(V d) { const float up = std::clamp(d.z * 0.5f + 0.5f, 0.f, 1.f), window = std::pow(std::max(dot(d, unit({-0.7f, 0.5f, 0.5f})), 0.f), 12.f); return V{0.05f, 0.07f, 0.10f} * (1 - up) + V{0.32f, 0.40f, 0.50f} * up + V{1.2f, 1.1f, 1.0f} * window; }

void portrait(const Body &b, V face, float tall, float side, const std::string &file) {
    std::map<std::string, std::shared_ptr<Skin>> skins;
    for (const Piece &p : b.pieces) skins[p.skin] = skin(p.skin);
    const V camera = face + V{std::sin(side), std::cos(side), 0.06f} * (tall * 4.2f);
    const Eye e = eye(camera, face, 4.2f / 0.5f, false);
    const V sun = unit({-0.62f, 0.72f, 0.62f}), back = unit({0.75f, -0.60f, 0.35f}), fill = unit({0.8f, 0.7f, 0.05f});
    std::vector<float> shade(size_t(SHADE) * SHADE, 1e9f), depth(size_t(WIDE) * WIDE, 1e9f);
    auto hole = [&](const Piece &p, const std::array<u16, 3> &f, const float (&k)[3]) {
        const auto &s = skins[p.skin]; if (!s || !s->holes) return false;
        const Corner &a = p.corners[f[0]], &q = p.corners[f[1]], &r = p.corners[f[2]];
        return look(*s, a.u * k[0] + q.u * k[1] + r.u * k[2], a.v * k[0] + q.v * k[1] + r.v * k[2]).a < 0.5f;
    };
    const Eye light = eye(face + sun * 3, face, 1 / (tall * 1.1f), true);
    triangles(b, light, SHADE, shade, [&](const Piece &p, const std::array<u16, 3> &f, const float (&k)[3], int, int) { return !hole(p, f, k); });
    std::vector<V> out(size_t(WIDE) * WIDE);
    for (int y = 0; y < WIDE; y++) for (int x = 0; x < WIDE; x++) {      // behind: dark, with a glow
        const float u = float(x) / WIDE - 0.55f, v = float(y) / WIDE - 0.6f, glow = std::exp(-(u * u + v * v) * 5);
        out[size_t(y) * WIDE + x] = V{0.003f, 0.005f, 0.010f} + V{0.010f, 0.028f, 0.060f} * glow;
    }
    triangles(b, e, WIDE, depth, [&](const Piece &p, const std::array<u16, 3> &f, const float (&k)[3], int x, int y) {
        const Corner &a = p.corners[f[0]], &q = p.corners[f[1]], &r = p.corners[f[2]];
        const auto &s = skins[p.skin];
        Texel t{{0.5f, 0.5f, 0.5f}, 1};
        if (s) t = look(*s, a.u * k[0] + q.u * k[1] + r.u * k[2], a.v * k[0] + q.v * k[1] + r.v * k[2]);
        if (s && s->holes && t.a < 0.5f) return false;
        const V at_ = a.at * k[0] + q.at * k[1] + r.at * k[2], n = unit(a.normal * k[0] + q.normal * k[1] + r.normal * k[2]), to = unit(e.from - at_);
        const V m = seen(light, at_ + n * (tall * 0.008f), SHADE);
        float lit = 0;
        for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) { const int sx = int(m.x) + i * 2, sy = int(m.y) + j * 2; lit += sx < 0 || sy < 0 || sx >= SHADE || sy >= SHADE || shade[size_t(sy) * SHADE + sx] > m.z - tall * 0.012f; }
        lit /= 25;
        auto falls = [&](V d, float wrap) { return std::max((dot(n, d) + wrap) / (1 + wrap), 0.f); };
        const float rim = std::pow(1 - std::max(dot(n, to), 0.f), 3.f), up = n.z * 0.5f + 0.5f;
        const V base = linear(t.c);
        V c = base * (V{2.15f, 1.98f, 1.76f} * (falls(sun, 0.15f) * lit) + V{0.24f, 0.33f, 0.48f} * falls(fill, 0.4f) + V{0.14f, 0.18f, 0.25f} * (0.4f + 0.6f * up) + V{0.45f, 1.05f, 1.8f} * (falls(back, 0) * 0.9f));
        c = c + V{0.10f, 0.24f, 0.42f} * (rim * falls(back, 0.3f));
        const float gloss = s && s->shiny ? 1 - t.a : 0;
        c = c + V{1.0f, 0.93f, 0.82f} * (std::pow(std::max(dot(n, unit(sun + to)), 0.f), gloss > 0 ? 50.f : 22.f) * lit * (0.07f + 0.6f * gloss));
        if (gloss > 0) c = c + around(n * (2 * dot(n, to)) - to) * (gloss * 0.55f);
        out[size_t(y) * WIDE + x] = c;
        return true;
    });
    std::string d(18, 0);
    d[2] = 2; d[12] = char(SIZE & 255); d[13] = char(SIZE >> 8); d[14] = d[12]; d[15] = d[13]; d[16] = 24;
    for (int y = 0; y < SIZE; y++) for (int x = 0; x < SIZE; x++) {
        V c;
        for (int j = 0; j < MORE; j++) for (int i = 0; i < MORE; i++) { V v = out[size_t(y * MORE + j) * WIDE + size_t(x * MORE + i)]; v = {v.x / (v.x * 0.35f + 1) * 1.35f, v.y / (v.y * 0.35f + 1) * 1.35f, v.z / (v.z * 0.35f + 1) * 1.35f}; c = c + v * (1.f / (MORE * MORE)); }
        for (float v : {c.z, c.y, c.x}) d += char(u8(std::pow(std::clamp(v, 0.f, 1.f), 1 / 2.2f) * 255 + 0.5f));
    }
    if (FILE *f = fopen(file.c_str(), "wb")) { fwrite(d.data(), 1, d.size(), f); fclose(f); }
}

// ---- Who they are
struct Rows {                   // a table of the game (2DA)
    std::map<std::string, size_t> columns; std::vector<std::vector<std::string>> rows;
    explicit Rows(const char *name) {
        const std::string d = game_file(name, TABLE);
        if (d.compare(0, 8, "2DA V2.b")) return;
        size_t p = 9, e = d.find('\0', p);
        if (e == std::string::npos) return;
        for (size_t t; p < e && (t = d.find('\t', p)) != std::string::npos && t < e; p = t + 1) columns.emplace(low(d.substr(p, t - p)), columns.size());
        const u32 many = read<u32>(d, e + 1), wide = u32(columns.size());
        p = e + 5;
        for (u32 i = 0; i < many; i++) { const size_t t = d.find('\t', p); if (t == std::string::npos) return; p = t + 1; }
        const size_t words = p + 2ull * many * wide + 2;
        for (u32 r = 0; r < many; r++) { rows.emplace_back(); for (u32 c = 0; c < wide; c++) rows.back().push_back(letters(d, words + read<u16>(d, p + 2ull * (size_t(r) * wide + c)), 64)); }
    }
    std::string operator()(int row, const char *column) const { const auto c = columns.find(column); return c == columns.end() || row < 0 || size_t(row) >= rows.size() ? "" : low(rows[size_t(row)][c->second]); }
    int number(int row, const char *column) const { const std::string s = (*this)(row, column); return s.empty() ? -1 : atoi(s.c_str()); }
};
struct Job { std::string file, body, head, face; };     // face: another texture for the head, or none
void make(const Job &j, const std::string &folder) {
    Body b;
    if (!load(j.body, {}, b)) return;
    V face; float tall = 0.335f, side = 0.26f;
    if (!j.head.empty()) {
        const auto hook = b.places.find("headhook");
        Body h;
        if (hook == b.places.end() || !load(j.head, {hook->second, {}}, h)) return;
        const auto left = h.places.find("eyela"), right = h.places.find("eyera");
        const auto size = h.room.find("head");
        if (left != h.places.end() && right != h.places.end()) face = (left->second + right->second) * 0.5f; else if (size != h.room.end()) face = (size->second.first + size->second.second) * 0.5f; else face = hook->second + V{0, 0.05f, 0.06f};
        face = {face.x * 0.5f, face.y - 0.05f, face.z - 0.018f};
        const std::string usual = h.pieces[0].skin;
        for (Piece &p : h.pieces) { if (!j.face.empty() && p.skin == usual) p.skin = j.face; b.pieces.push_back(std::move(p)); }
    } else {
        auto size = b.room.find("head");
        if (size == b.room.end()) size = b.room.begin();
        const auto part = b.places.find("head_g");
        if (size != b.room.end() && size->first == "head") { const V a = size->second.first, c = size->second.second; face = (a + c) * 0.5f; tall = std::max({c.x - a.x, c.z - a.z, 0.3f}) * 1.25f; }
        else if (part != b.places.end()) { face = part->second + V{0, 0, 0.06f}; tall = 0.62f; }
        else return;
        side = 0.42f;
    }
    portrait(b, face, tall, side, folder + "/" + j.file + ".tga");
}
}

void portraits_make(const std::string &folder) {
    namespace fs = std::filesystem;
    // Made again when the program, or what the player has in "override", changes
    u64 sum = STYLE; std::error_code e;
    for (const auto &f : fs::directory_iterator(host_path(".\\override"), e)) { u64 one = 1469598103934665603ull; for (char c : f.path().filename().string()) one = (one ^ u8(c)) * 1099511628211ull; std::error_code no; sum += one * (f.file_size(no) | 1); }
    const std::string mark = folder + "/portraits.txt", now = std::to_string(sum);
    if (FILE *f = fopen(mark.c_str(), "rb")) { char old[32] = {}; const size_t n = fread(old, 1, 31, f); fclose(f); if (n && now == old) return; }
    const Rows who("portraits"), looks("appearance"), heads("heads");
    std::vector<Job> jobs;
    for (int i = 0; i < int(who.rows.size()); i++) {
        const std::string name = who(i, "baseresref");
        int look_ = who.number(i, "appearancenumber");
        if (look_ < 0) look_ = who.number(i, "appearance_s");
        if (look_ < 0 && name == "po_ptrask") for (int k = 0; k < int(looks.rows.size()); k++) if (looks(k, "label") == "unique_trask") look_ = k;
        if (name.empty() || look_ < 0) continue;
        const bool parts = looks(look_, "modeltype") == "b"; const int head = parts ? looks.number(look_, "normalhead") : -1;
        const std::string body = parts ? looks(look_, "modelb") : looks(look_, "race"), on = heads(head, "head");
        if (body.empty() || (parts && on.empty())) continue;
        jobs.push_back({name, body, on, ""});
        static const char *const darker[4][2] = {{"baseresrefe", "headtexe"}, {"baseresrefve", "headtexve"}, {"baseresrefvve", "headtexvve"}, {"baseresrefvvve", "headtexvvve"}};
        for (const auto &d : darker) if (const std::string n = who(i, d[0]), t = heads(head, d[1]); !n.empty() && !t.empty()) jobs.push_back({n, body, on, t});
    }
    std::atomic<size_t> next{0};
    std::vector<std::thread> hands;
    for (unsigned i = 0; i < std::clamp(std::thread::hardware_concurrency(), 1u, 8u); i++) hands.emplace_back([&] { for (size_t n; (n = next++) < jobs.size();) make(jobs[n], folder); });
    for (std::thread &t : hands) t.join();
    note("portraits: %d", int(jobs.size()));
    if (FILE *f = fopen(mark.c_str(), "wb")) { fputs(now.c_str(), f); fclose(f); }
}
