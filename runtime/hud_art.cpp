// The pictures of our interface. Each is made of a few shapes, computed for the size it has on this screen, so it is sharp
// at every resolution. The game reads them as if they were in its `override` folder.
#include "hud.hpp"
#include "menu.hpp"
#include "pad.hpp"
#include <map>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../third_party/stb/stb_truetype.h"
#pragma GCC diagnostic pop

extern "C" { extern const u8 font_title[]; }

HudSizes hud_sizes{300, 30, 246, 34, 124, 38, 66, 98, 86, 66, 58, 184, 84, 480, 40};

namespace {
struct Color { float r, g, b, a = 1; };
constexpr Color DARK{0.02f, 0.03f, 0.05f, 0.80f}, BLUE{0.25f, 0.68f, 1.0f}, DIM{0.16f, 0.42f, 0.66f}, RED{1.0f, 0.27f, 0.22f}, GLOW{0.10f, 0.30f, 0.48f, 0.85f}, EMBER{0.42f, 0.09f, 0.08f, 0.85f}, WHITE{0.93f, 0.97f, 1.0f};
struct Point { float x, y; };

// ---- Shapes: how far a point is from their edge, less than zero inside
float box(Point p, float x, float y, float w, float h, float r) {
    const float a = std::abs(p.x - x - w / 2) - w / 2 + r, b = std::abs(p.y - y - h / 2) - h / 2 + r;
    return std::hypot(std::max(a, 0.f), std::max(b, 0.f)) + std::min(std::max(a, b), 0.f) - r;
}
float circle(Point p, float x, float y, float r) { return std::hypot(p.x - x, p.y - y) - r; }
float line(Point p, Point a, Point b, float half) {
    const float dx = b.x - a.x, dy = b.y - a.y, t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy), 0.f, 1.f);
    return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy) - half;
}
float polygon(Point p, const std::vector<Point> &v) {
    float d = 1e9f; bool in = false;
    for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++) {
        d = std::min(d, line(p, v[i], v[j], 0));
        if ((v[i].y > p.y) != (v[j].y > p.y) && p.x < (v[j].x - v[i].x) * (p.y - v[i].y) / (v[j].y - v[i].y) + v[i].x) in = !in;
    }
    return in ? -d : d;
}
float ring(float d, float half) { return std::abs(d) - half; }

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
float equipment(Point p) {      // a blaster
    return std::min({polygon(p, {{2, 7}, {17, 7}, {17, 8.3f}, {22, 8.3f}, {22, 10.2f}, {17, 10.2f}, {17, 12}, {10.5f, 12}, {8.6f, 18.5f}, {4.4f, 18.5f}, {6, 12}, {2, 11}}), box(p, 8, 4, 6, 1.6f, 0.5f), ring(box(p, 10.2f, 11.5f, 3.6f, 3.4f, 1.3f), 0.55f)});
}
float inventory(Point p) {      // a backpack
    const float body = std::max(box(p, 4.5f, 7, 15, 14, 3.2f), -box(p, 7.6f, 13.4f, 8.8f, 1.3f, 0.3f));
    return std::min(body, ring(box(p, 8.6f, 3, 6.8f, 7, 2.6f), 0.8f));
}
float character(Point p) { return std::min(circle(p, 12, 7.4f, 4.3f), std::max(box(p, 4, 13.6f, 16, 14, 6.5f), p.y - 21)); }
float abilities(Point p) {      // a star with four rays
    const float x = std::abs(p.x - 12), y = std::abs(p.y - 12), star = 1.7f - 0;
    return std::min(polygon({x, y}, {{-0.01f, -0.01f}, {9.8f, 0}, {star + 0.9f, star + 0.9f}, {0, 9.8f}}), circle(p, 12, 12, 2.6f));
}
float messages(Point p) {
    float d = std::max(polygon(p, {{3, 5}, {21, 5}, {21, 17}, {11, 17}, {7, 21}, {7, 17}, {3, 17}}) - 0.6f, -box(p, 6, 8, 12, 1.5f, 0.4f));
    return std::max(d, -box(p, 6, 12, 8, 1.5f, 0.4f));
}
float quests(Point p) {         // a list with ticks
    float d = 1e9f;
    for (int i = 0; i < 3; i++) { const float y = 6 + 6 * float(i); d = std::min({d, box(p, 10, y - 0.9f, 11, 1.8f, 0.6f), line(p, {3.2f, y}, {4.8f, y + 1.7f}, 0.75f), line(p, {4.8f, y + 1.7f}, {7.4f, y - 1.9f}, 0.75f)}); }
    return d;
}
float map_icon(Point p) {       // a pin
    return std::max(std::min(circle(p, 12, 9, 6.3f), polygon(p, {{6.4f, 11.8f}, {17.6f, 11.8f}, {12, 21.6f}})), -circle(p, 12, 9, 2.4f));
}
float options(Point p) {        // sliders
    float d = 1e9f; const float at[3] = {15.5f, 8, 13};
    for (int i = 0; i < 3; i++) { const float y = 6 + 6 * float(i); d = std::min({d, std::max(box(p, 3, y - 0.8f, 18, 1.6f, 0.6f), -circle(p, at[i], y, 3.1f)), circle(p, at[i], y, 2.2f)}); }
    return d;
}
float pause_icon(Point p) { return std::min(box(p, 6.6f, 5, 3.8f, 14, 0.9f), box(p, 13.6f, 5, 3.8f, 14, 0.9f)); }
float solo(Point p) {           // one, with the others behind
    const float front = character(p);
    const float left = std::min(circle(p, 4.6f, 9, 2.6f), std::max(box(p, 0.2f, 13, 8.4f, 9, 3.6f), p.y - 18.6f)), right = std::min(circle(p, 19.4f, 9, 2.6f), std::max(box(p, 15.4f, 13, 8.4f, 9, 3.6f), p.y - 18.6f));
    return std::min(front, std::max(std::min(left, right), 1.2f - front));
}
float stealth(Point p) {        // an eye, with a line across
    const float eye = std::max(circle(p, 12, 19.2f, 12), circle(p, 12, 4.8f, 12)), shape = std::max(eye, -std::max(eye + 1.7f, -circle(p, 12, 12, 2.7f)));
    return std::min(std::max(shape, 1.1f - line(p, {4.5f, 19.5f}, {19.5f, 4.5f}, 0.8f)), line(p, {4.5f, 19.5f}, {19.5f, 4.5f}, 0.8f));
}
void draw_icon(Picture &i, Icon icon, Color k, float x, float y, float size) { i.shape(k, [&](Point p) { return icon({(p.x - x) * 24 / size, (p.y - y) * 24 / size}) * size / 24; }); }

Color faint(Color c, float a) { c.a = a; return c; }
}

// ---- Letters. The game takes them from a picture with the places of all 256; how large they are does not depend on its pixels
static void draw_font(const std::string &folder, const char *name, const u8 *file, float height, float scale) {
    // In the code page of the language: here the one of western Europe
    static const u16 special[32] = {0x20ac, 0, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0, 0x17d, 0, 0, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0, 0x17e, 0x178};
    stbtt_fontinfo font;
    if (!stbtt_InitFont(&font, file, 0)) return;
    const float cell = height * 1.32f, s = scale;               // of the game
    const int side = int(std::ceil(cell * s)) + 2;
    int size = 2048;            // larger than the letters of the game, which the renderer enlarges by itself
    while (size < 16 * side) size *= 2;
    const float k = stbtt_ScaleForMappingEmToPixels(&font, height * s);
    int up, down, gap; stbtt_GetFontVMetrics(&font, &up, &down, &gap);
    const float base = std::round(height * 0.98f * s);
    Picture sheet(float(size), float(size), 1);
    std::string low, high;
    for (int c = 0; c < 256; c++) {
        const int code = c >= 128 && c < 160 ? special[c - 128] : c;
        int advance = 0, bearing = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        const int x = c % 16 * side, y = c / 16 * side;
        if (code >= 32) {
            stbtt_GetCodepointHMetrics(&font, code, &advance, &bearing);
            stbtt_GetCodepointBitmapBox(&font, code, k, k, &x0, &y0, &x1, &y1);
            const int w = x1 - x0, h = y1 - y0;
            if (w > 0 && h > 0) {
                std::vector<u8> bits(size_t(w) * h);
                stbtt_MakeCodepointBitmap(&font, bits.data(), w, h, w, k, k, code);
                for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
                    const int px = x + std::max(x0, 0) + i, py = y + int(base) + y0 + j;
                    if (px >= size || py < 0 || py >= size) continue;
                    float *p = &sheet.c[(size_t(py) * size + px) * 4];
                    for (int n = 0; n < 4; n++) p[n] = std::max(p[n], float(bits[size_t(j) * w + i]) / 255);
                }
            }
        }
        const float wide = std::round(float(advance) * k);
        char row[96];
        snprintf(row, sizeof row, "%f %f 0\r\n", double(x) / size, 1 - double(y) / size); low += row;
        snprintf(row, sizeof row, "%f %f 0\r\n", double(float(x) + wide) / size, 1 - double(float(y) + std::round(cell * s)) / size); high += row;
    }
    // The game puts an a or a b after the name of every font: the smaller or the larger letters
    for (const char *size_name : {"a", "b"}) {
        const std::string whole = std::string(name) + size_name;
        sheet.save(folder, whole.c_str());
        FILE *f = fopen((folder + "/" + whole + ".txi").c_str(), "wb");
        if (!f) return;
        // A whole number for the height of a line: places are whole, and a line that does not fit is not drawn
        fprintf(f, "mipmap 0\r\ncompresstexture 0\r\ndownsamplemax 0\r\ndownsamplemin 0\r\nnumchars 256\r\nfontheight %f\r\nbaselineheight %f\r\ntexturewidth %f\r\nspacingR 0.0\r\nspacingB 0.0\r\ncaretindent -0.01\r\nupperleftcoords 256\r\n%slowerrightcoords 256\r\n%s",
                double(std::floor(cell) / 100), double(height * 0.98f / 100), double(float(size) / s / 100), low.c_str(), high.c_str());
        fclose(f);
    }
}

void hud_draw(const std::string &folder, float s) {
    const HudSizes &z = hud_sizes;
    auto frame = [&](const char *name, float w, float h, Color fill, Color edge, float round) { Picture p(w, h, s); p.frame(fill, edge, w, h, round); p.save(folder, name); };
    { Picture p(8, 8, 1); p.save(folder, "rfh_none"); }
    auto flat = [&](const char *name, Color k) { Picture p(8, 8, 1); p.shape(k, [](Point) { return -9.f; }); p.save(folder, name); };
    flat("rfh_vit", {0.86f, 0.16f, 0.15f}); flat("rfh_force", {0.24f, 0.62f, 1.0f}); 
    // The game draws the name only as far as the end of the health below it: that one has an empty part, as high as the frame needs
    auto health = [&](const char *name, Color k) { Picture p(8, 14, s); p.shape(k, [](Point q) { return q.y - 6; }); p.save(folder, name); };
    health("rfh_friend", {0.20f, 0.62f, 0.95f}); health("rfh_enemy", {0.88f, 0.18f, 0.15f}); health("rfh_poison", {0.35f, 0.78f, 0.25f});
    flat("rfh_empty", {0.10f, 0.13f, 0.18f, 0.9f});

    const float name_height = float(z.name_line + 14);
    frame("rfh_name", float(z.name_width), name_height, DARK, BLUE, 8);
    frame("rfh_namer", float(z.name_width), name_height, DARK, RED, 8);
    frame("rfh_message", float(z.message_width), float(z.message_height), DARK, RED, 8);
    frame("rfh_queue", float(z.queue_width), float(z.queue_height), DARK, DIM, 10);
    frame("rfh_menu", float(z.menu_width), float(z.menu_height), DARK, DIM, 8);
    frame("rfh_mapback", float(z.map + 8), float(z.map + 8), faint(DARK, 0), BLUE, 6);      // it is drawn over the map
    frame("rfh_leader", float(z.leader_width), float(z.leader_height), DARK, BLUE, 8);
    frame("rfh_member", float(z.friend_width), float(z.friend_height), DARK, DIM, 7);
    frame("rfh_text", float(z.name_width), 24, {DARK.r, DARK.g, DARK.b, 0.6f}, faint(DIM, 0), 6);

    const float sw = float(z.slot_width), sh = float(z.slot_height);
    frame("rfh_slot", sw, sh, DARK, DIM, 9); frame("rfh_sloth", sw, sh, GLOW, BLUE, 9);
    frame("rfh_slotr", sw, sh, DARK, RED, 9); frame("rfh_slotrh", sw, sh, EMBER, RED, 9);
    for (int down = 0; down < 2; down++) for (int lit = 0; lit < 2; lit++) {
        Picture p(sw, 14, s);
        const float a = 9.5f, b = 5;           // both point up: the game turns the lower one
        p.shape(lit ? WHITE : BLUE, [&](Point q) { return std::min(line(q, {sw / 2 - 5, a}, {sw / 2, b}, 0.95f), line(q, {sw / 2 + 5, a}, {sw / 2, b}, 0.95f)); });
        p.save(folder, down ? lit ? "rfh_downh" : "rfh_down" : lit ? "rfh_uph" : "rfh_up");
    }
    static const struct { const char *name; Icon icon; } menu[] = {{"equ", equipment}, {"inv", inventory}, {"cha", character}, {"abi", abilities}, {"msg", messages}, {"jou", quests}, {"map", map_icon}, {"opt", options}};
    for (const auto &m : menu) for (int lit = 0; lit < 2; lit++) {
        Picture p(30, 30, s);
        if (lit) p.shape(GLOW, [](Point q) { return box(q, 1, 1, 28, 28, 6); });
        draw_icon(p, m.icon, lit ? WHITE : BLUE, 5, 5, 20);
        p.save(folder, (std::string("rfh_") + m.name + (lit ? "h" : "")).c_str());
    }
    static const struct { const char *name; Icon icon; } switches[] = {{"pause", pause_icon}, {"solo", solo}, {"stealth", stealth}};
    for (const auto &m : switches) for (int state = 0; state < 4; state++) {        // 1: pointed at, 2: on
        const bool lit = state & 1, on = state & 2;
        Picture p(34, 34, s);
        p.frame(on ? Color{BLUE.r, BLUE.g, BLUE.b, 0.92f} : lit ? GLOW : DARK, on || lit ? BLUE : DIM, 34, 34, 8);
        draw_icon(p, m.icon, on ? Color{0.02f, 0.05f, 0.09f} : lit ? WHITE : BLUE, 7, 7, 20);
        p.save(folder, (std::string("rfh_") + m.name + char('0' + state)).c_str());
    }
    { Picture p(32, 32, s); auto arrow = [](Point q) { return polygon(q, {{16, 7}, {22.5f, 24}, {16, 20}, {9.5f, 24}}); };
      p.shape({0.02f, 0.05f, 0.09f}, [&](Point q) { return arrow(q) - 1.2f; }); p.shape(WHITE, arrow); p.save(folder, "rfh_arrow"); }
    // What is around the target, under the names of the game: corners, the same on a thin ring, darts for the one to attack, and the arrow to a target out of sight
    for (int enemy = 0; enemy < 2; enemy++) {
        const Color k = enemy ? RED : BLUE;
        const std::string kind = enemy ? "hostile" : "friendly";
        auto corners = [](Point q) { q = {32 - std::fabs(q.x - 32), 32 - std::fabs(q.y - 32)}; return std::max(ring(box(q, 7, 7, 60, 60, 9), 1.1f), std::max(q.x, q.y) - 20); };
        auto quarters = [](Point q) { const float x = std::fabs(q.x - 32), y = std::fabs(q.y - 32); return std::max(ring(circle(q, 32, 32, 27), 1.5f), std::fabs(x - y) - 9); };
        { Picture p(64, 64, 2); p.shape(k, corners); p.save(folder, (kind + "reticle").c_str(), true); }
        { Picture p(64, 64, 2); p.shape(faint(k, 0.25f), [](Point q) { return ring(circle(q, 32, 32, 27), 0.7f); }); p.shape(k, quarters); p.save(folder, (kind + "reticle2").c_str(), true); }
        { Picture p(64, 64, 2); p.shape(k, [](Point q) { return std::min(line(q, {12, 32}, {40, 12}, 2.6f), line(q, {12, 32}, {40, 52}, 2.6f)); }); p.save(folder, (kind + "arrow").c_str(), true); }
    }
    { Picture p(64, 64, 2); p.shape(RED, [](Point q) { q = {32 - std::fabs(q.x - 32), 32 - std::fabs(q.y - 32)}; return std::min(line(q, {20, 20}, {20, 9}, 1.5f), line(q, {20, 20}, {9, 20}, 1.5f)); }); p.save(folder, "combatreticle", true); }
    draw_font(folder, "rfh_font", font_title, 17, s);
    draw_font(folder, "rfh_small", font_title, 14, s);
}

// ---- The buttons of a controller, and words next to them
static std::map<std::string, PromptSize> sizes_made;
PromptSize prompt_size(const std::string &name) { const auto i = sizes_made.find(name); return i == sizes_made.end() ? PromptSize{0, 0} : i->second; }

struct Letters {
    stbtt_fontinfo font; bool good;
    Letters() : good(stbtt_InitFont(&font, font_title, 0)) {}
    static u32 next(const char *&s) { const u8 c = u8(*s++); return c < 0x80 ? c : (c & 31u) << 6 | (u8(*s++) & 63u); }      // Latin letters, in UTF-8
    float width(const char *s, float height) const {
        const float k = stbtt_ScaleForMappingEmToPixels(&font, height);
        float w = 0;
        while (*s) { int a, b; stbtt_GetCodepointHMetrics(&font, int(next(s)), &a, &b); w += float(a) * k; }
        return w;
    }
    // From x, with the capitals about the line y
    void write(Picture &p, const char *s, float x, float y, float height, Color c) const {
        const float k = stbtt_ScaleForMappingEmToPixels(&font, height * p.scale);
        int x0, y0, x1, y1;
        stbtt_GetCodepointBox(&font, 'H', &x0, &y0, &x1, &y1);
        const int base = int(std::lround(y * p.scale + float(y1) * k / 2));
        float at_x = x * p.scale;
        while (*s) {
            const int code = int(next(s));
            int a, b; stbtt_GetCodepointHMetrics(&font, code, &a, &b);
            const float part = at_x - std::floor(at_x);
            stbtt_GetCodepointBitmapBoxSubpixel(&font, code, k, k, part, 0, &x0, &y0, &x1, &y1);
            const int w = x1 - x0, h = y1 - y0;
            if (w > 0 && h > 0) {
                std::vector<u8> bits(size_t(w) * h);
                stbtt_MakeCodepointBitmapSubpixel(&font, bits.data(), w, h, w, k, k, part, 0, code);
                for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
                    const int px = int(std::floor(at_x)) + x0 + i, py = base + y0 + j;
                    if (px < 0 || py < 0 || px >= p.w || py >= p.h) continue;
                    float *o = &p.c[(size_t(py) * p.w + px) * 4];
                    const float cover = float(bits[size_t(j) * w + i]) / 255, rgb[4] = {c.r, c.g, c.b, 1};
                    for (int n = 0; n < 4; n++) o[n] = o[n] * (1 - cover) + rgb[n] * cover;
                }
            }
            at_x += float(a) * k;
        }
    }
};

void prompts_draw(const std::string &folder, float s) {
    const Letters letters;
    if (!letters.good) return;
    constexpr float H = 20, LARGER = 1.15f;         // drawn 20 high, shown 23
    auto whole = [](float v) { return int(std::lround(v * LARGER)); };
    auto start = [&](float width) { Picture p(float(whole(width)), float(whole(H)), s); p.scale = s * LARGER; return p; };
    auto save = [&](const Picture &p, const std::string &name, float width) { p.save(folder, name.c_str()); sizes_made[name] = {whole(width), whole(H)}; };
    constexpr Color KEY{0.05f, 0.06f, 0.09f, 0.92f}, EDGE{0.75f, 0.82f, 0.90f};
    auto write = [&](Picture &p, const char *text, float width, Color c, float height = 14) { letters.write(p, text, (width - letters.width(text, height)) / 2, H / 2, height, c); };
    for (int kind = PAD_XBOX; kind < PAD_LABELS; kind++) for (int b = 0; b < PAD_BUTTONS; b++) {
        const bool cross = b >= PAD_UP && b <= PAD_RIGHT, face = b <= PAD_Y, middle = b == PAD_BACK || b == PAD_START, stick = b == PAD_L3 || b == PAD_R3;
        const float width = face || cross || stick ? 20 : 28;
        Picture p = start(width);
        const std::string name = std::string("rfp_") + (kind == PAD_PLAYSTATION ? 'p' : kind == PAD_STEAM ? 's' : 'x') + std::to_string(b);
        if (cross) {            // the whole cross, with one arm lit
            auto arms = [](Point q) { return std::min(box(q, 7, 1.5f, 6, 17, 1.6f), box(q, 1.5f, 7, 17, 6, 1.6f)); };
            p.shape(KEY, [&](Point q) { return arms(q) - 0.6f; });
            p.shape(EDGE, [&](Point q) { return ring(arms(q), 0.55f); });
            const int turn = b - PAD_UP;
            p.shape(WHITE, [&](Point q) { return turn == 0 ? box(q, 7.8f, 2.3f, 4.4f, 5.6f, 0.8f) : turn == 1 ? box(q, 7.8f, 12.1f, 4.4f, 5.6f, 0.8f) : turn == 2 ? box(q, 2.3f, 7.8f, 5.6f, 4.4f, 0.8f) : box(q, 12.1f, 7.8f, 5.6f, 4.4f, 0.8f); });
        } else if (face) {
            static constexpr Color xbox[4] = {{0.42f, 0.80f, 0.30f}, {0.95f, 0.32f, 0.27f}, {0.30f, 0.62f, 1.0f}, {0.98f, 0.80f, 0.20f}}, station[4] = {{0.50f, 0.68f, 1.0f}, {1.0f, 0.42f, 0.40f}, {0.95f, 0.58f, 0.85f}, {0.32f, 0.85f, 0.72f}};
            const Color c = kind == PAD_PLAYSTATION ? station[b] : xbox[b];
            p.shape(KEY, [](Point q) { return circle(q, 10, 10, 9.2f); });
            p.shape(c, [](Point q) { return ring(circle(q, 10, 10, 8.7f), 0.6f); });
            if (kind != PAD_PLAYSTATION) { static const char *const names[] = {"A", "B", "X", "Y"}; write(p, names[b], width, c, 15); }
            else p.shape(c, [&](Point q) {
                if (b == PAD_A) return std::min(line(q, {6.6f, 6.6f}, {13.4f, 13.4f}, 0.8f), line(q, {13.4f, 6.6f}, {6.6f, 13.4f}, 0.8f));
                if (b == PAD_B) return ring(circle(q, 10, 10, 4.2f), 0.8f);
                if (b == PAD_X) return ring(box(q, 6.3f, 6.3f, 7.4f, 7.4f, 0.3f), 0.8f);
                return std::min({line(q, {10, 5.4f}, {14.4f, 12.8f}, 0.8f), line(q, {14.4f, 12.8f}, {5.6f, 12.8f}, 0.8f), line(q, {5.6f, 12.8f}, {10, 5.4f}, 0.8f)});
            });
        } else if (stick) {
            p.shape(KEY, [](Point q) { return circle(q, 10, 10, 9.2f); });
            p.shape(EDGE, [](Point q) { return std::min(ring(circle(q, 10, 10, 8.7f), 0.5f), ring(circle(q, 10, 10, 6.6f), 0.35f)); });
            write(p, b == PAD_L3 ? "L" : "R", width, WHITE, 12);
        } else {
            const float low = middle ? 3 : 1.5f;
            p.shape(KEY, [&](Point q) { return box(q, 1, low, width - 2, H - 2 * low, 5); });
            p.shape(EDGE, [&](Point q) { return ring(box(q, 1.3f, low + 0.3f, width - 2.6f, H - 2 * low - 0.6f, 4.7f), 0.5f); });
            if (!middle) write(p, pad_label(b, PadLabels(kind)), width, WHITE, 13);
            else p.shape(WHITE, [&](Point q) {
                if (kind == PAD_STEAM) { const float d = b == PAD_BACK ? -1 : 1; return polygon(q, {{14 + 4 * d, 10}, {14 - 3 * d, 6.2f}, {14 - 3 * d, 13.8f}}); }
                if (b == PAD_START) return std::min({line(q, {10, 7}, {18, 7}, 0.7f), line(q, {10, 10}, {18, 10}, 0.7f), line(q, {10, 13}, {18, 13}, 0.7f)});
                if (kind == PAD_XBOX) return std::min(ring(box(q, 9.5f, 6, 6, 5, 0.6f), 0.6f), ring(box(q, 12.5f, 9, 6, 5, 0.6f), 0.6f));
                return std::min({line(q, {14, 13}, {14, 7}, 0.7f), line(q, {10.8f, 13}, {9.4f, 8}, 0.7f), line(q, {17.2f, 13}, {18.6f, 8}, 0.7f)});
            });
        }
        save(p, name, width);
    }
    static const struct { const char *name, *italian, *english; } words[] = {
        {"rfp_ok", "Conferma", "Select"}, {"rfp_back", "Indietro", "Back"}, {"rfp_tabs", "Schede", "Tabs"}, {"rfp_who", "Personaggio", "Character"},
        {"rfp_choose", "Scegli", "Choose"}, {"rfp_next", "Continua", "Continue"}, {"rfp_target", "Bersaglio", "Target"}, {"rfp_act", "Azione", "Action"}};
    for (const auto &i : words) {
        const char *text = game_italian() ? i.italian : i.english;
        const float width = std::ceil(letters.width(text, 15)) + 12;
        Picture p = start(width);
        p.shape({DARK.r, DARK.g, DARK.b, 0.7f}, [&](Point q) { return box(q, 0.5f, 1, width - 1, H - 2, 6); });
        write(p, text, width, WHITE, 15);
        save(p, i.name, width);
    }
}
