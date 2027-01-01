// The window before the game. Everything is a list of rows, so that mouse, keyboard and controller do the same things.
#include "display.hpp"
#include "files.hpp"
#include "mods.hpp"
#include "update.hpp"
#include "launcher.hpp"
#include "version.hpp"
#include "pad.hpp"
#include "settings.hpp"
#include <SDL.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <deque>
#include <mutex>
#include <thread>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "../third_party/stb/stb_truetype.h"
#define STBI_NO_STDIO
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "../third_party/stb/stb_image.h"
#pragma GCC diagnostic pop
extern "C" { extern const u8 logo_png[], logo_png_end[], icon_png[], icon_png_end[], font_text[], font_text_end[], font_title[], font_title_end[], font_cyrillic[]; }
namespace fs = std::filesystem;

namespace {
constexpr SDL_Color GOLD{222, 180, 112, 255}, PALE{226, 232, 240, 255}, DIM{138, 154, 176, 255}, CARD{16, 26, 44, 225}, LIT{34, 54, 86, 240}, RED{240, 130, 110, 255}, INK{24, 18, 8, 255};
struct Box { float x, y, w, h; bool has(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; } };

SDL_Window *window; SDL_Renderer *renderer;
float scale = 1;                        // the layout is made for 1120x700
int width = 1120, height = 700;         // of the window, in that measure

// ---- Drawing
void shape(Box b, float radius, SDL_Color top, SDL_Color bottom) {      // a box with round corners and soft edges
    std::vector<SDL_Vertex> v; std::vector<int> n;
    const float x = b.x * scale, y = b.y * scale, w = b.w * scale, h = b.h * scale, r = std::min(radius * scale, std::min(w, h) / 2);
    auto colour = [&](float at, bool out) { const float t = std::clamp((at - y) / std::max(h, 1.0f), 0.0f, 1.0f); auto mix = [&](u8 a, u8 c) { return u8(a + (c - a) * t); };
        return SDL_Color{mix(top.r, bottom.r), mix(top.g, bottom.g), mix(top.b, bottom.b), out ? u8(0) : mix(top.a, bottom.a)}; };
    v.push_back({{x + w / 2, y + h / 2}, colour(y + h / 2, false), {}});
    const int steps = 8, points = 4 * (steps + 1);
    for (int c = 0; c < 4; c++) for (int i = 0; i <= steps; i++) {
        const float a = float(M_PI) / 2 * (float(c) + float(i) / steps), cx = c == 0 || c == 3 ? x + w - r : x + r, cy = c < 2 ? y + h - r : y + r;
        for (float d : {-0.5f, 0.5f}) { const float px = cx + (r + d) * std::cos(a), py = cy + (r + d) * std::sin(a); v.push_back({{px, py}, colour(py, d > 0), {}}); }
    }
    for (int i = 0; i < points; i++) { const int a = 1 + 2 * i, c = 1 + 2 * ((i + 1) % points); for (int k : {0, a, c, a, a + 1, c, c, a + 1, c + 1}) n.push_back(k); }
    SDL_RenderGeometry(renderer, nullptr, v.data(), int(v.size()), n.data(), int(n.size()));
}
void shape(Box b, float radius, SDL_Color c) { shape(b, radius, c, c); }
void veil(SDL_Color c) { SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a); SDL_RenderFillRect(renderer, nullptr); }
void arrow(float x, float y, float size, int way, SDL_Color c) {        // way: -1 left, 1 right, 2 down
    SDL_Vertex v[3];
    const float s = size * scale; x *= scale; y *= scale;
    if (way == 2) { v[0].position = {x - s, y - s * 0.55f}; v[1].position = {x + s, y - s * 0.55f}; v[2].position = {x, y + s * 0.65f}; }
    else { v[0].position = {x - s * 0.55f * float(way), y - s}; v[1].position = {x - s * 0.55f * float(way), y + s}; v[2].position = {x + s * 0.65f * float(way), y}; }
    for (auto &p : v) p.color = c;
    SDL_RenderGeometry(renderer, nullptr, v, 3, nullptr, 0);
}

// ---- Text
struct Glyph { SDL_Texture *texture; int w, h, left, top; float advance; };
struct Font { stbtt_fontinfo info; std::map<std::pair<int, int>, Glyph> made; } fonts[2];
stbtt_fontinfo cyrillic;               // for the letters that the others do not have, as in the name of a folder
int next_letter(const char *&s) {       // UTF-8
    const u8 *p = reinterpret_cast<const u8 *>(s);
    int c = *p, more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    if (more) c &= 0x3f >> more;
    s++;
    while (more-- && (*s & 0xc0) == 0x80) c = c << 6 | (*s++ & 0x3f);
    return c;
}
const Glyph &glyph(Font &f, int size, int c) {
    auto [i, fresh] = f.made.try_emplace({size, c});
    Glyph &g = i->second;
    if (!fresh) return g;
    const bool other = !stbtt_FindGlyphIndex(&f.info, c) && stbtt_FindGlyphIndex(&cyrillic, c);
    const stbtt_fontinfo *const from = other ? &cyrillic : &f.info;
    float s = stbtt_ScaleForPixelHeight(&f.info, float(size));
    if (other) s *= 0.93f * stbtt_ScaleForMappingEmToPixels(&cyrillic, 1) / stbtt_ScaleForMappingEmToPixels(&f.info, 1);     // capitals as high
    int advance, bearing;
    stbtt_GetCodepointHMetrics(from, c, &advance, &bearing);
    g = {nullptr, 0, 0, 0, 0, float(advance) * s};
    if (u8 *bits = stbtt_GetCodepointBitmap(from, s, s, c, &g.w, &g.h, &g.left, &g.top)) {
        std::vector<u32> all(size_t(g.w * g.h));
        for (size_t k = 0; k < all.size(); k++) all[k] = 0xffffff | u32(bits[k]) << 24;
        g.texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, g.w, g.h);
        SDL_UpdateTexture(g.texture, nullptr, all.data(), g.w * 4);
        SDL_SetTextureBlendMode(g.texture, SDL_BLENDMODE_BLEND);
        stbtt_FreeBitmap(bits, nullptr);
    }
    return g;
}
enum Align { LEFT, MIDDLE, RIGHT };
float text_width(const std::string &s, float size, bool title = false) {
    float w = 0;
    for (const char *p = s.c_str(); *p;) w += glyph(fonts[title], int(size * scale + 0.5f), next_letter(p)).advance;
    return w / scale;
}
void text(const std::string &s, float x, float y, float size, SDL_Color c, bool title = false, Align align = LEFT) {      // y: the middle of the letters
    Font &f = fonts[title];
    const int pixels = int(size * scale + 0.5f);
    float at = x * scale - (align == LEFT ? 0 : text_width(s, size, title) * scale / (align == MIDDLE ? 2 : 1));
    const float base = std::round(y * scale + float(pixels) * 0.24f);
    for (const char *p = s.c_str(); *p;) {
        const Glyph &g = glyph(f, pixels, next_letter(p));
        if (g.texture) {
            SDL_Rect to{int(std::round(at)) + g.left, int(base) + g.top, g.w, g.h};
            SDL_SetTextureColorMod(g.texture, c.r, c.g, c.b); SDL_SetTextureAlphaMod(g.texture, c.a);
            SDL_RenderCopy(renderer, g.texture, nullptr, &to);
        }
        at += g.advance;
    }
}
std::string shortened(std::string s, float size, float room) {          // loses its beginning: the end of a path says more
    if (text_width(s, size) <= room) return s;
    while (!s.empty() && text_width("..." + s, size) > room) { s.erase(0, 1); while (!s.empty() && (s[0] & 0xc0) == 0x80) s.erase(0, 1); }
    return "..." + s;
}
std::vector<std::string> lines(const std::string &s, float size, float room) {
    std::vector<std::string> out(1);
    for (size_t i = 0; i < s.size();) {
        size_t e = std::min(s.find(' ', i), s.size());
        const std::string word = s.substr(i, e - i);
        if (!out.back().empty() && text_width(out.back() + " " + word, size) > room) out.emplace_back();
        out.back() += (out.back().empty() ? "" : " ") + word;
        i = e + 1;
    }
    return out;
}

// ---- Pictures
struct Picture { int w = 0, h = 0; std::vector<u8> bits; SDL_Texture *texture = nullptr; int made = 0; } logo, back;
void picture_load(Picture &p, const u8 *data, size_t size) { int n; if (u8 *b = stbi_load_from_memory(data, int(size), &p.w, &p.h, &n, 4)) { p.bits.assign(b, b + p.w * p.h * 4); stbi_image_free(b); } }
void picture_size(Picture &p, int w) {      // each pixel is the mean of what it covers
    if (p.bits.empty() || p.made == w || w < 1) return;
    p.made = w;
    const int h = std::max(p.h * w / p.w, 1);
    std::vector<u8> out(size_t(w * h * 4));
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const int x0 = x * p.w / w, x1 = std::max((x + 1) * p.w / w, x0 + 1), y0 = y * p.h / h, y1 = std::max((y + 1) * p.h / h, y0 + 1);
        u32 sum[4] = {};
        for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) { const u8 *s = &p.bits[size_t(4 * (j * p.w + i))]; for (int k = 0; k < 3; k++) sum[k] += u32(s[k]) * s[3]; sum[3] += s[3]; }
        u8 *d = &out[size_t(4 * (y * w + x))];
        for (int k = 0; k < 3; k++) d[k] = u8(sum[3] ? sum[k] / sum[3] : 0);
        d[3] = u8(sum[3] / u32((x1 - x0) * (y1 - y0)));
    }
    if (p.texture) SDL_DestroyTexture(p.texture);
    p.texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
    SDL_UpdateTexture(p.texture, nullptr, out.data(), w * 4);
    SDL_SetTextureBlendMode(p.texture, SDL_BLENDMODE_BLEND);
}

// ---- What can be chosen
struct Row {
    std::string label, hint;
    std::vector<std::string> options;           // empty: a button, or only a title without `press`
    int value = 0; bool slider = false;
    std::function<void(int)> set;
    std::function<void()> press;
    std::vector<std::pair<std::string, std::function<void()>>> buttons = {};       // small ones at the right, instead of options
    bool title() const { return options.empty() && !press && buttons.empty(); }
};
enum Page { GAME, VIDEO, SOUND, CONTROLLER, MODS, PAGES };
struct Settings {
    int format = 0, size = 0, interface_size = 75, full = 1, smooth = 0, vsync = 1, aniso = 1, effects = 1, shadows = 1, soft = 1, grass = 1, textures = 2, brightness = 57, echo = 1;
    int hud = 1, menus = 1, scene_shadows = 2, corners = 2, rays = 0, ray_shadows = 1, ray_mirrors = 1, ray_light = 1;
    PadSettings pad;
} chosen;
std::vector<PictureSize> sizes;                 // of the chosen format. [0]: the largest that fits in the screen, written 0x0
std::string folder, message; bool bad;          // message: at the bottom; bad: in red
const char *const VIDEO_PART = "Graphics Options", *const SOUND_PART = "Sound Options", *const OUR_PART = "KOTOR Reforged";

PictureSize screen_now() { SDL_DisplayMode m{1920, 1080}; SDL_GetDesktopDisplayMode(0, &m); return {m.w, m.h}; }
void sizes_make(int format) {
    const PictureSize whole = largest_picture(format, screen_now());
    sizes = {{0, 0}};
    for (PictureSize z : sizes_of_format(format, screen_now())) if (z.width != whole.width || z.height != whole.height) sizes.push_back(z);
}
void settings_open() {
    files_start(folder.c_str(), reforged_places());
    Settings s;
    s.format = format_from_settings();
    sizes_make(s.format);
    PictureSize now{};
    if (std::sscanf(setting(OUR_SETTINGS, OUR_PART, "Resolution").c_str(), "%dx%d", &now.width, &now.height) == 2 && now.width >= 320 && now.height >= 240) {
        for (size_t i = 1; i < sizes.size(); i++) if (sizes[i].width == now.width && sizes[i].height == now.height) s.size = int(i);
        const PictureSize whole = largest_picture(s.format, screen_now());
        if (!s.size && of_format(now, s.format) && (now.width != whole.width || now.height != whole.height)) { s.size = int(sizes.size()); sizes.push_back(now); }
    }
    s.interface_size = std::clamp(setting(OUR_SETTINGS, OUR_PART, "Interface", 75), 25, 100);
    auto ours = [](const char *name, int &v, int high) { v = std::clamp(setting(OUR_SETTINGS, OUR_PART, name, v), 0, high); };
    ours("Hud", s.hud, 1); ours("Menus", s.menus, 1); ours("SceneShadows", s.scene_shadows, 3); ours("AmbientOcclusion", s.corners, 3); ours("RayTracing", s.rays, 3); ours("RayShadows", s.ray_shadows, 1); ours("RayReflections", s.ray_mirrors, 1); ours("RayLight", s.ray_light, 1);
    auto game = [](const char *name, int &v, int low, int high) { v = std::clamp(setting(GAME_SETTINGS, VIDEO_PART, name, v), low, high); };
    game("FullScreen", s.full, 0, 1); game("Anti Aliasing", s.smooth, 0, 8); game("V-Sync", s.vsync, 0, 1); game("Anisotropy", s.aniso, 1, 16); game("Frame Buffer", s.effects, 0, 1); game("Shadows", s.shadows, 0, 1);
    game("Soft Shadows", s.soft, 0, 1); game("Grass", s.grass, 0, 1); game("Texture Quality", s.textures, 0, 2); game("Brightness", s.brightness, 0, 100);
    // The original leaves the echo off; here it is on until somebody chooses
    if (!setting(OUR_SETTINGS, OUR_PART, "Launcher").empty()) s.echo = setting(GAME_SETTINGS, SOUND_PART, "EAX", 0) != 0;
    s.pad.read();
    chosen = s;
}
bool settings_save() {
    const Settings &s = chosen;
    auto n = [](int v) { return std::to_string(v); };
    const PictureSize size = sizes[size_t(s.size)];
    bool good = settings_change(OUR_SETTINGS, OUR_PART, {{"Format", formats[s.format].name}, {"Resolution", n(size.width) + "x" + n(size.height)}, {"Interface", n(s.interface_size)}, {"Hud", n(s.hud)}, {"Menus", n(s.menus)}, {"Launcher", "1"},
                                                              {"SceneShadows", n(s.scene_shadows)}, {"AmbientOcclusion", n(s.corners)}, {"RayTracing", n(s.rays)}, {"RayShadows", n(s.ray_shadows)}, {"RayReflections", n(s.ray_mirrors)}, {"RayLight", n(s.ray_light)}}) && s.pad.write();
    good = good && settings_change(GAME_SETTINGS, VIDEO_PART, {{"FullScreen", n(s.full)}, {"Anti Aliasing", n(s.smooth)}, {"V-Sync", n(s.vsync)}, {"Anisotropy", n(s.aniso)}, {"Frame Buffer", n(s.effects)}, {"Shadows", n(s.shadows)},
                                                                 {"Soft Shadows", n(s.soft)}, {"Grass", n(s.grass)}, {"Texture Quality", n(s.textures)}, {"Brightness", n(s.brightness)}});
    return good && settings_change(GAME_SETTINGS, SOUND_PART, s.echo ? std::vector<std::pair<std::string, std::string>>{{"EAX", "3"}, {"Force Software", "0"}} : std::vector<std::pair<std::string, std::string>>{{"EAX", "0"}});
}

std::string converter();
// ---- Work that takes time, away from the window
std::atomic<int> working{0};                    // 1: a dialog of the system, 2: something with a bar
std::mutex lock; std::string found, step, wrong; int percent, result; bool ready;      // of that work
std::string doing, doing_more; std::atomic<bool> cancel{false}; bool can_cancel;        // what the bar says
enum { FOLDER, PROGRAM, IMAGE, ARCHIVE, LOOK, MOD, UPDATE } asked;
FILE *report;
void begin(int kind, std::function<void()> f) { working = kind; ready = false; std::thread([f] { f(); std::lock_guard<std::mutex> g(lock); ready = true; }).detach(); }

bool no_image() { return find_image().empty() || (image_is_old() && !converter().empty()); }
std::string converter() {                       // the folder with what makes kotor.img, in the packages that have it
    std::error_code e;
    const std::string p = program_place() + "converter/";
    return fs::exists(p + "tools/prepare.py", e) ? p : "";
}
std::string game_program() {                    // swkotor.exe, however it is written
    std::error_code e;
    for (auto i = fs::directory_iterator(folder, e); !e && i != fs::directory_iterator(); i.increment(e))
        if (!SDL_strcasecmp(i->path().filename().string().c_str(), "swkotor.exe")) return i->path().string();
    return "";
}
std::string python(const std::string &p) {
#ifdef _WIN32
    return p + "python/python.exe";
#else
    return p + "python/bin/python3";
#endif
}
void make_image(const std::string &exe) {
    const std::string p = converter();
    percent = 0; step.clear(); asked = IMAGE; can_cancel = false;
    doing = say("Preparo il gioco", "Preparing the game"); doing_more = say("Converto il tuo swkotor.exe. Succede solo la prima volta.", "Converting your swkotor.exe. This only happens the first time.");
    report = fopen((user_place() + "converter.log").c_str(), "w");
    begin(2, [=] {
        result = run_program({python(p), "-I", p + "tools/prepare.py", exe, user_place()}, [](const std::string &l) {
            std::lock_guard<std::mutex> g(lock);
            if (report) { fprintf(report, "%s\n", l.c_str()); fflush(report); }
            int n = 0;
            if (std::sscanf(l.c_str(), "@ %d", &n) == 1) percent = n;
        });
        if (report) fclose(report);
        report = nullptr;
    });
}

// ---- The state of the window
Page page = GAME; int focus = -1, focus_button = 0; float scroll = 0;             // focus: a row; -1: the pages at the left; -2: the button to play
bool keys_used = false;                 // the choice is shown for keyboard and controller only
std::vector<Row> rows;
struct Popup { bool open = false; std::string title; std::vector<std::string> options; int value = 0; float scroll = 0; std::function<void(int)> set; std::vector<std::string> notes = {}; } popup;
bool leaving = false, wrong_program = false, restarting = false;
std::atomic<bool> playing{false}, played{false};        // the game is open; it has just been closed
int game_code;
std::vector<std::pair<Box, std::function<void()>>> spots;       // what the mouse can press now
std::vector<Box> row_boxes;
float content = 0;                      // the height of all rows
constexpr float SIDE = 300, TOP = 96, FOOT = 74;

const KnownMod *asked_for;                      // the mod whose archive is being chosen; null for one that we do not know
void install_begin(const std::string &archive, const KnownMod *known, bool erase);
void install_looked(); void install_unread(); void install_done(); void mods_read();
void browse(const std::string &at, bool archives = false) {     // without a dialog of the desktop: folders in a list, with the archives too if wanted
    std::vector<std::string> names; std::error_code e;
    for (auto i = fs::directory_iterator(at, e); !e && i != fs::directory_iterator(); i.increment(e)) { std::error_code f; const std::string n = i->path().filename().string(); if (n[0] != '.' && (i->is_directory(f) || (archives && is_archive(n)))) names.push_back(n); }
    std::sort(names.begin(), names.end());
    names.insert(names.begin(), "..");
    popup = {true, at, names, 0, 0, [=](int i) {
        const std::string next = (i ? fs::path(at) / names[size_t(i)] : fs::path(at).parent_path()).string();
        std::error_code f;
        if (archives) { if (fs::is_directory(next, f)) browse(next, true); else install_begin(next, asked_for, false); }
        else if (is_game(next)) { folder = next; remember_game(folder); settings_open(); message.clear(); } else browse(next);
    }};
}
void choose_folder() {
    if (!can_ask()) { const char *home = getenv("HOME"); browse(home ? home : "/"); return; }
    asked = FOLDER;
    begin(1, [] { std::string f = ask_folder(); std::lock_guard<std::mutex> g(lock); found = f; });
}
void start_game() {
    message.clear(); bad = false; playing = true; page = GAME; focus = -1;
    pad_stop();                 // the controller is for the game now
    std::thread([f = folder] { game_code = run_game(f); played = true; }).detach();
}
void game_closed() {
    if (!played) return;
    played = false; playing = false;
    pad_start();
    settings_open();            // the options of the game may have changed them
    if ((bad = game_code != 0)) message = say("Il gioco si è chiuso con un errore: vedi kotor-reforged.log in ", "The game closed with an error: see kotor-reforged.log in ") + user_place();
}
bool locked() {
    if (playing) { message = say("Il gioco è aperto: chiudilo per cambiare le impostazioni.", "The game is running: close it to change the settings."); bad = false; }
    return playing;
}
void play() {
    if (working || playing) return;
    message.clear(); bad = true;
    if (!is_game(folder)) { message = say("Scegli prima la cartella del gioco.", "Choose the game folder first."); page = GAME; focus = 0; return; }
    if (!settings_save()) { message = say("Non riesco a scrivere le impostazioni nella cartella del gioco.", "The settings cannot be saved in the game folder."); return; }
    if (no_image()) {
        if (converter().empty()) { message = say("Manca kotor.img, e questo pacchetto non ha gli strumenti per crearlo.", "kotor.img is missing, and this package has no tools to make it."); return; }
        const std::string exe = game_program();
        if (exe.empty()) { message = say("Nella cartella del gioco non c'è swkotor.exe.", "There is no swkotor.exe in the game folder."); return; }
        make_image(exe);
        return;
    }
    start_game();
}
void work_done() {
    std::lock_guard<std::mutex> g(lock);
    if (!working || !ready) return;
    working = 0; bad = true;
    if (asked == FOLDER && !found.empty()) {
        if (!is_game(found)) message = say("In questa cartella non c'è il gioco: manca il file chitin.key.", "The game is not in this folder: chitin.key is missing.");
        else { folder = found; remember_game(folder); settings_open(); message.clear(); }
    } else if (asked == PROGRAM && !found.empty()) make_image(found);
    else if (asked == ARCHIVE && !found.empty()) install_begin(std::exchange(found, ""), asked_for, false);
    else if (asked == LOOK || asked == MOD || asked == UPDATE) {
        if (asked == MOD) mods_read();
        if (asked == LOOK && !wrong.empty()) install_unread();
        if (!wrong.empty()) { message = std::exchange(wrong, ""); return; }
        if (asked == LOOK) install_looked(); else if (asked == MOD) install_done(); else restarting = leaving = true;
    }
    else if (asked == IMAGE) {
        wrong_program = result == 3 || result == 4;
        if (!result && !no_image()) { start_game(); return; }
        message = result == 3 ? say("Lo swkotor.exe di Steam è cifrato e non si può preparare: serve quello di GOG 1.03.", "The Steam swkotor.exe is encrypted and cannot be converted: the GOG 1.03 one is needed.")
                : result == 4 ? say("Questo swkotor.exe non è quello di GOG 1.03, l'unico che so preparare.", "This is not the GOG 1.03 swkotor.exe, the only one that can be converted.")
                : say("La preparazione non è riuscita: vedi converter.log in ", "The preparation failed: see converter.log in ") + (result == 3 || result == 4 ? "" : user_place());
        page = GAME;
    }
    found.clear();
}

// ---- Mods
void percent_set(int n) { std::lock_guard<std::mutex> g(lock); percent = n; }
void bar(decltype(asked) what, const std::string &title, const std::string &more, std::function<std::string()> f) {
    percent = 0; asked = what; cancel = false; can_cancel = true; doing = title; doing_more = more;
    begin(2, [f] { const std::string w = f(); std::lock_guard<std::mutex> g(lock); wrong = w; });
}
std::vector<Mod> mods; std::string mods_of;             // the ones installed, and in which folder of the game
void mods_read() { mods = mods_list(folder); mods_of = folder; }
struct Installing { std::string archive, id, name; bool erase = false; ModContent content; } installing;    // erase: the archive goes away at the end
struct Waiting { const KnownMod *mod = nullptr; std::map<std::string, u64> before, now; u32 since = 0, looked = 0; u64 partial = 0; } waiting;     // for the browser

std::string name_of(const std::string &path) { return fs::path(path).filename().string(); }
std::string lower(std::string s) { for (char &c : s) c = c >= 'A' && c <= 'Z' ? char(c + 32) : c; return s; }
std::string megabytes(u64 n) { return n >> 30 ? std::to_string(n >> 30) + "." + std::to_string((n >> 20) % 1024 * 10 / 1024) + " GB" : std::to_string(n >> 20) + " MB"; }
void fail(const std::string &m) { message = m; bad = true; }

void install_begin(const std::string &archive, const KnownMod *known, bool erase) {
    waiting = {};
    installing = {archive, known ? known->id : mod_id(archive), known ? known->name : fs::path(archive).stem().string(), erase, {}};
    bar(LOOK, say("Guardo la mod", "Reading the mod"), name_of(archive), [] { installing.content = mod_look(installing.archive); return installing.content.wrong; });
    can_cancel = false;
}
void install_choice(size_t c) {
    bar(MOD, say("Installo la mod", "Installing the mod"), installing.name + ", " + megabytes(installing.content.choices[c].size),
        [c, f = folder] { return mod_install(f, installing.archive, installing.content, c, installing.id, installing.name, percent_set, cancel); });
}
void install_looked() {             // the archive was read: which of its folders?
    const auto &all = installing.content.choices;
    if (all.size() == 1) { install_choice(0); return; }
    std::vector<std::string> names;
    for (const auto &c : all) names.push_back(c.folder);
    popup = {true, say("Quale versione?", "Which version?"), names, 0, 0, [](int i) { install_choice(size_t(i)); }};
}
void install_done() {
    bad = false;
    message = installing.name + say(": installata.", ": installed.");
    if (installing.content.left_out) message += say(" Non ho copiato ", " Not copied: ") + std::to_string(installing.content.left_out) + say(" file che vanno in altre cartelle del gioco.", " files for other folders of the game.");
    if (!installing.erase) return;
    std::error_code e;
    if (fs::remove(installing.archive, e)) message += say(" Ho cancellato ", " Deleted: ") + name_of(installing.archive) + ".";
    else message += say(" Non riesco a cancellare ", " Cannot delete ") + installing.archive + ".";
    for (fs::path p = fs::path(installing.archive).parent_path(); p.string().find("kotor-reforged-mods") != std::string::npos && fs::remove(p, e);) p = p.parent_path();       // our folder of downloads, when it is empty
}
std::map<std::string, u64> downloads() {
    std::map<std::string, u64> all;
    for (const std::string &p : download_places()) {
        std::error_code e;
        for (auto i = fs::directory_iterator(p, e); !e && i != fs::directory_iterator(); i.increment(e)) { std::error_code f; if (i->is_regular_file(f)) { const u64 n = i->file_size(f); if (!f) all[i->path().string()] = n; } }
    }
    return all;
}
void browser_open(const KnownMod *k) {
    waiting = {};
    waiting.mod = k; waiting.before = waiting.now = downloads(); waiting.since = waiting.looked = SDL_GetTicks();
    message.clear();
    open_page(k->mirrors);
}
// The file of a mod at its known address, or else the page of the mirrors, in this window, where the player presses one. Here is how the download goes
struct Site {
    const KnownMod *mod = nullptr; Talk talk; bool direct = false, loaded = false, inside = false, busy = false; FILE *log = nullptr; std::string problem, name; Box shown{};
    bool downloading = false; u64 got = 0, size = 0; std::deque<std::pair<u32, u64>> past;      // of the last seconds, for the speed
} site;
fs::path download_place(const KnownMod *k) { return fs::path(folder) / "kotor-reforged-mods" / "download" / k->id; }
void download_place_clean(const KnownMod *k, bool all = false) {       // without the files that are not complete, or any, and the folders if they are empty
    std::error_code e;
    std::vector<fs::path> parts;
    for (auto i = fs::directory_iterator(download_place(k), e); !e && i != fs::directory_iterator(); i.increment(e)) if (all || name_of(i->path().string()).find(".part") != std::string::npos) parts.push_back(i->path());
    for (const fs::path &p : parts) fs::remove(p, e);
    fs::path p = download_place(k);
    for (int i = 0; i < 3 && fs::remove(p, e); i++) p = p.parent_path();
}
Box site_box() { return {12, 74, float(width) - 24, float(height) - 74 - 52}; }
std::string site_place() { const Box b = site.shown; auto n = [](float v) { return std::to_string(int(v * scale)); }; return n(b.x) + " " + n(b.y) + " " + n(b.w) + " " + n(b.h); }
void site_close() {
    const KnownMod *k = std::exchange(site.mod, nullptr);
    if (site.downloading) site.talk.tell("cancel");
    site.talk.end();
    if (site.log) fclose(std::exchange(site.log, nullptr));
    if (k) download_place_clean(k);
}
void site_open(const KnownMod *k, bool page = false) {      // `page`: not from the known address
    message.clear();
    std::error_code e;
    fs::create_directories(download_place(k), e);
    if (!fs::is_directory(download_place(k), e)) { fail(say("Non riesco a scrivere nella cartella del gioco.", "The game folder cannot be written.")); return; }
    download_place_clean(k, true); fs::create_directories(download_place(k), e);
    waiting = {};
    site.mod = k; site.loaded = site.downloading = false; site.busy = true;
    if ((site.log = fopen((user_place() + "download.log").c_str(), page ? "a" : "w"))) fprintf(site.log, "KOTOR Reforged %s, %s\n", VERSION, page ? "page" : "file");
    site.problem.clear(); site.shown = site_box();
    const char *other = getenv("KOTOR_MOD_FILE"), *file = other ? other : k->file;     // the variables are for tests
    if ((site.direct = !page && file)) {
        site.inside = false;
        if (!site.talk.start({own_program(), "--fetch", file, download_place(k).string(), "ModDB"})) { site_close(); site_open(k, true); }
        return;
    }
    const std::string number = window_number(window), place = site_place();
    site.inside = number != "0";
    const char *test = getenv("KOTOR_MIRRORS");
    std::vector<std::string> words = {own_program(), "--web", number, test ? test : k->mirrors, download_place(k).string(), std::to_string(scale)};
    for (size_t i = 0; i < place.size();) { const size_t end = std::min(place.find(' ', i), place.size()); words.push_back(place.substr(i, end - i)); i = end + 1; }
    if (!site.talk.start(words)) { site_close(); browser_open(k); }
}
void site_look() {
    if (!site.mod) return;
    const KnownMod *k = site.mod;
    if (const Box b = site_box(); b.w != site.shown.w || b.h != site.shown.h) { site.shown = b; site.talk.tell("place " + site_place()); }
    std::string l;
    while (site.mod && site.talk.hear(l)) {
        const size_t cut = std::min(l.find(' '), l.size());
        const std::string word = l.substr(0, cut), rest = cut < l.size() ? l.substr(cut + 1) : "";
        if (site.log && word != "got") { fprintf(site.log, "%u %s\n", SDL_GetTicks(), l.c_str()); fflush(site.log); }
        if (word == "going") site.busy = true; else if (word != "got" && word != "went" && word != "type" && word != "window") site.busy = false;
        if (word == "none") {
            site_close(); browser_open(k);
#ifdef _WIN32
            message = say("Qui manca WebView2 di Microsoft Edge, che mostra le pagine nel launcher: uso il tuo browser.", "Microsoft Edge WebView2, which shows pages in the launcher, is missing: using your browser.");
#else
            message = say("Per vedere la pagina qui dentro installa WebKitGTK (pacchetto webkit2gtk-4.1, su Ubuntu libwebkit2gtk-4.1-0). Intanto uso il tuo browser.", "To see the page in here install WebKitGTK (package webkit2gtk-4.1, on Ubuntu libwebkit2gtk-4.1-0). Using your browser for now.");
#endif
            bad = false;
        } else if (word == "loaded") { site.loaded = true; site.problem.clear(); }
        else if (word == "broken" && site.direct) { site_close(); site_open(k, true); }         // the address is no longer good: the player chooses
        else if (word == "broken") { site.problem = rest; site.talk.tell("hide"); }
        else if (word == "open" && (!rest.compare(0, 8, "https://") || !rest.compare(0, 7, "http://"))) open_page(rest.c_str());
        else if (word == "start") {
            const size_t name = std::min(rest.find(' '), rest.size());
            site.size = std::strtoull(rest.c_str(), nullptr, 10); site.name = name < rest.size() ? rest.substr(name + 1) : "mod.zip";
            site.got = 0; site.past.clear(); site.downloading = true; site.problem.clear();
            site.talk.tell("hide");
            std::error_code e;
            if (const auto space = fs::space(download_place(k), e); !e && space.available < site.size) { site_close(); fail(say("Sul disco del gioco non c'è posto per il download: ", "The disk of the game has no room for the download: ") + megabytes(site.size)); }
        } else if (word == "got") site.got = std::strtoull(rest.c_str(), nullptr, 10);
        else if (word == "failed") { site.downloading = false; site.problem = rest; }
        else if (word == "done") {
            std::error_code e;
            const fs::path file = download_place(k) / site.name;
            if (const u64 there = fs::file_size(file.string() + ".part", e); e || there < site.size) {       // the server went away
                fs::remove(file.string() + ".part", e);
                site.downloading = false; site.problem = say("Il download si è interrotto prima della fine.", "The download stopped before the end.");
                continue;
            }
            fs::rename(file.string() + ".part", file, e);
            site.downloading = false;
            site_close();
            if (e) fail(say("Non riesco a scrivere nella cartella del gioco.", "The game folder cannot be written.")); else install_begin(file.string(), k, true);
        }
    }
    if (site.mod && site.direct && site.talk.over()) {      // it ends by itself after a problem
        if (site.problem.empty()) site.problem = say("Il download si è interrotto prima della fine.", "The download stopped before the end.");
        site.downloading = false;
    } else if (site.mod && site.talk.over()) { site_close(); if (site.inside) { browser_open(k); message = say("La pagina nel launcher si è chiusa: uso il tuo browser.", "The page in the launcher closed: using your browser."); bad = false; } }
    const u32 now = SDL_GetTicks();
    if (site.downloading && (site.past.empty() || now - site.past.back().first >= 250)) { site.past.push_back({now, site.got}); while (site.past.size() > 2 && now - site.past.front().first > 4000) site.past.pop_front(); }
}
void install_unread() {         // what we downloaded is not a mod: it must not be offered again
    if (installing.erase && installing.archive.find("kotor-reforged-mods") != std::string::npos) for (const KnownMod &k : known_mods) if (installing.id == k.id) download_place_clean(&k, true);
}
void site_mirror() {            // another one: back to the page
    if (site.direct) { const KnownMod *k = site.mod; const bool again = !site.downloading; site_close(); site_open(k, !again); return; }
    if (site.downloading) site.talk.tell("cancel");
    site.downloading = false;
    if (!site.problem.empty() && !site.loaded) { const KnownMod *k = site.mod; site_close(); site_open(k); return; }
    site.problem.clear();
    site.talk.tell("show");
}
void download_begin(const KnownMod *k) {
    std::string there;              // maybe the player has it already
    std::error_code e;
    for (auto i = fs::directory_iterator(download_place(k), e); !e && i != fs::directory_iterator(); i.increment(e)) if (is_archive(i->path().string())) there = i->path().string();      // it could not be installed the last time
    if (there.empty()) for (const auto &[f, n] : downloads()) if (n && is_archive(f) && k->is_file(lower(name_of(f)))) there = f;
    if (there.empty()) { site_open(k); return; }
    popup = {true, name_of(there), {say("È già nei download: installa questo", "Already downloaded: install this one"), say("Scarica di nuovo", "Download again")}, 0, 0,
             [=](int i) { if (i) site_open(k); else install_begin(there, k, true); }};
}
void downloads_look() {             // once a second, while the browser downloads
    if (!waiting.mod || working || popup.open || playing || SDL_GetTicks() - waiting.looked < 1000) return;
    waiting.looked = SDL_GetTicks();
    const auto all = downloads();
    const auto old = std::exchange(waiting.now, all);
    std::string other;
    waiting.partial = 0;
    for (const auto &[f, n] : all) {
        const auto b = waiting.before.find(f);
        if (b != waiting.before.end() && b->second == n) continue;
        const std::string name = lower(name_of(f)), end = fs::path(name).extension().string();
        if (end == ".part" || end == ".crdownload" || end == ".download" || end == ".opdownload") { waiting.partial = std::max(waiting.partial, n); continue; }
        const auto o = old.find(f);
        // Finished: it does not grow, and has no unfinished one at its side
        if (!n || !is_archive(f) || o == old.end() || o->second != n || all.count(f + ".part") || all.count(f + ".crdownload")) continue;
        if (waiting.mod->is_file(name)) { install_begin(f, waiting.mod, true); return; }
        other = f;
    }
    if (other.empty() || waiting.partial) return;
    popup = {true, say("È la mod che aspettavo?", "Is this the mod?"), {say("Sì, installa ", "Yes, install ") + name_of(other), say("No, aspetta ancora", "No, keep waiting")}, 0, 0,
             [other, n = all.at(other)](int i) { if (!waiting.mod) return; if (i) waiting.before[other] = n; else install_begin(other, waiting.mod, true); }};
}
void choose_archive(const KnownMod *k) {
    asked_for = k;
    if (!can_ask()) { const char *home = getenv("HOME"); browse(home ? home : "/", true); return; }
    asked = ARCHIVE;
    begin(1, [] { std::string f = ask_archive(); std::lock_guard<std::mutex> g(lock); found = f; });
}

// ---- Updates
std::atomic<int> update_state{0};               // 1: looking, 2: done
Release release; std::string update_wrong; bool update_quiet;           // quiet: nobody asked, so problems are not told
void update_begin(bool quiet) {
    if (update_state == 1 || !update_allowed()) return;
    update_quiet = quiet; update_state = 1;
    std::thread([] { static const std::atomic<bool> never{false}; Release r; const std::string w = update_look(r, never); { std::lock_guard<std::mutex> g(lock); release = r; update_wrong = w; } update_state = 2; }).detach();
}
Release update_found() { std::lock_guard<std::mutex> g(lock); return update_state == 2 ? release : Release{}; }
void update_show() {
    const Release r = update_found();
    if (r.version.empty() || playing) return;
    const bool can = update_can_install();
    std::vector<std::string> o;
    if (can) o.push_back(say("Installa e riapri il launcher", "Install and open the launcher again"));
    o.push_back(say("Apri la pagina della versione", "Open the page of the release")); o.push_back(say("Non ora", "Not now"));
    popup = {true, say("Versione ", "Version ") + r.version, o, 0, 0, [r, can](int i) {
        if (i == int(can)) { open_page(r.page.c_str()); return; }
        if (i > int(can)) return;
        waiting = {};
        bar(UPDATE, say("Scarico l'aggiornamento", "Downloading the update"), say("Versione ", "Version ") + r.version, [r] { return update_install(r, percent_set, cancel); });
    }, r.news};
}

Row choice(const char *label, const char *hint, std::vector<std::string> options, int value, std::function<void(int)> set, bool slider = false) {
    value = std::clamp(value, 0, std::max(int(options.size()) - 1, 0));
    return {label, hint, std::move(options), value, slider, std::move(set), nullptr};
}
Row yes_no(const char *label, const char *hint, int &v) { return choice(label, hint, {"No", say("Sì", "Yes")}, v, [&v](int i) { v = i; }); }
Row flag(const char *label, const char *hint, bool &v) { return choice(label, hint, {"No", say("Sì", "Yes")}, v, [&v](int i) { v = i != 0; }); }
Row number(const char *label, const char *hint, int &v, int low, int high, int by, const char *unit) {
    std::vector<std::string> o;
    for (int i = low; i <= high; i += by) o.push_back(std::to_string(i) + unit);
    const int value = (std::clamp(v, low, high) - low + by / 2) / by;
    return {label, hint, o, value, true, [&v, low, by](int i) { v = low + i * by; }, nullptr};
}
Row one_of(const char *label, const char *hint, std::vector<std::pair<int, std::string>> list, int &v) {
    std::vector<std::string> o; int value = 0;
    for (size_t i = 0; i < list.size(); i++) { o.push_back(list[i].second); if (list[i].first <= v) value = int(i); }
    return {label, hint, o, value, false, [&v, list](int i) { v = list[size_t(i)].first; }, nullptr};
}
void make_rows() {
    rows.clear();
    Settings &s = chosen;
    const bool has = is_game(folder);
    if (page == GAME) {
        rows.push_back({say("Scegli la cartella del gioco", "Choose the game folder"), has ? folder : say("È quella con il file chitin.key. Vanno bene sia GOG sia Steam.", "The one with the file chitin.key. Both GOG and Steam are fine."), {}, 0, false, nullptr, choose_folder});
        if (wrong_program) rows.push_back({say("Scegli lo swkotor.exe di GOG", "Choose the GOG swkotor.exe"), say("Serve una volta sola, per preparare il gioco", "Needed only once, to prepare the game"), {}, 0, false, nullptr, [] {
            if (!can_ask()) return;
            asked = PROGRAM;
            begin(1, [] { std::string f = ask_program(); std::lock_guard<std::mutex> g(lock); found = f; });
        }});
        rows.push_back(choice(italian() ? "Lingua / Language" : "Language / Lingua", say("Solo per il launcher. Il gioco resta nella lingua della tua copia.", "For the launcher only. The game keeps the language of your copy."),
                              {say("Del sistema", "System default"), "Italiano", "English"}, language_now(), [](int i) { language_choose(Language(i)); message.clear(); }));
        rows.push_back({playing ? say("Il gioco è aperto", "The game is running") : no_image() ? say("Il gioco va ancora preparato", "The game has not been prepared yet") : say("Il gioco è pronto", "The game is ready"),
                        playing ? say("Quando lo chiudi puoi cambiare le impostazioni e giocare di nuovo.", "When you close it you can change the settings and play again.") : no_image() ? say("Al primo avvio il tuo swkotor.exe viene convertito. Ci vogliono uno o due minuti, una volta sola.", "Your swkotor.exe is converted on first launch. It takes a minute or two, only once.")
                                             : say("Premi Gioca per cominciare.", "Press Play to begin."), {}, 0, false, nullptr, nullptr});
        if (update_allowed()) {
            const Release news = update_found();
            std::string now; { std::lock_guard<std::mutex> g(lock); now = update_state == 1 ? say("Sto guardando su GitHub...", "Looking on GitHub...") : update_state != 2 || (update_quiet && !update_wrong.empty()) ? std::string(say("Versione ", "Version ")) + VERSION : !update_wrong.empty() ? update_wrong : say("Hai già l'ultima versione.", "You have the latest version."); }
            if (news.version.empty()) rows.push_back({say("Cerca aggiornamenti", "Check for updates"), now, {}, 0, false, nullptr, [] { update_begin(false); }});
            else rows.push_back({say("Nuova versione: ", "New version: ") + news.version, say("Guarda le novità e installala", "See what is new and install it"), {}, 0, false, nullptr, update_show});
            rows.push_back(choice(say("Cerca da solo all'avvio", "Check when the launcher opens"), say("Chiede a GitHub se c'è una versione nuova. Non installa niente da solo.", "Asks GitHub for a newer version. Nothing is installed by itself."), {"No", say("Sì", "Yes")}, look_for_updates(), [](int i) { look_for_updates(i != 0); }));
        }
    } else if (!has) rows.push_back({say("Scegli prima la cartella del gioco", "Choose the game folder first"), say("Le impostazioni sono salvate lì.", "The settings are saved there."), {}, 0, false, nullptr, [] { page = GAME; focus = 0; }});
    else if (page == VIDEO) {
        auto written = [](PictureSize z) { return std::to_string(z.width) + " x " + std::to_string(z.height); };
        const PictureSize screen = screen_now(), whole = largest_picture(s.format, screen);
        rows.push_back(choice(say("Formato", "Aspect ratio"), of_format(screen, s.format) ? say("La forma dell'immagine", "The shape of the picture")
                                  : say("Diverso da quello dello schermo: con bande nere", "Not the one of the desktop: with black bars"),
                              {say("Dello schermo", "Desktop"), formats[1].name, formats[2].name, formats[3].name}, s.format, [&s](int i) { s.format = i; s.size = 0; sizes_make(i); }));
        std::vector<std::string> o;
        for (const PictureSize &z : sizes) o.push_back(z.width ? written(z) : (of_format(screen, s.format) ? say("Dello schermo (", "Desktop (") : std::string(say("Massima (", "Largest ("))) + written(whole) + ")");
        rows.push_back(choice(say("Risoluzione", "Resolution"), say("Oltre quella dello schermo: più pulita, ma più pesante", "Higher than the desktop: cleaner, but slower"), o, s.size, [&s](int i) { s.size = i; }));
        rows.push_back(yes_no(say("Schermo intero", "Full screen"), "", s.full));
        rows.push_back(yes_no(say("Nuova interfaccia durante il gioco", "New interface during play"), say("Mappa, ritratti e azioni con la grafica di KOTOR Reforged. No: quella originale", "Map, portraits and actions in the style of KOTOR Reforged. No: the original one"), s.hud));
        rows.push_back(yes_no(say("Nuovi menu", "New menus"), say("Anche menu principale, dialoghi, avvisi e ritratti. No: quelli originali", "Also the main menu, conversations, notices and portraits. No: the original ones"), s.menus));
        rows.push_back(number(say("Grandezza di scritte e icone", "Text and icon size"), say("100%: come nel gioco originale a 800x600", "100%: same as the original game at 800x600"), s.interface_size, 25, 100, 5, "%"));
        rows.push_back(choice(say("Ombre migliori", "Better shadows"), say("Morbide, di personaggi e oggetti. Vanno su ogni scheda video", "Soft ones, of characters and things. On every graphics card"), {say("No", "Off"), say("Basse", "Low"), say("Medie", "Medium"), say("Alte", "High")}, s.scene_shadows, [&s](int i) { s.scene_shadows = i; }));
        rows.push_back(choice(say("Occlusione ambientale", "Ambient occlusion"), say("Angoli e punti di contatto più scuri. Va su ogni scheda video", "Darker corners and contacts. On every graphics card"), {say("No", "Off"), say("Bassa", "Low"), say("Media", "Medium"), say("Alta", "High")}, s.corners, [&s](int i) { s.corners = i; }));
        rows.push_back(choice("Ray tracing", say("Serve una GeForce RTX, Radeon RX 6000, Arc o più recente", "Needs a GeForce RTX, Radeon RX 6000, Arc or newer"),
                              {say("No", "Off"), say("Basso", "Low"), say("Medio", "Medium"), say("Alto", "High")}, s.rays, [&s](int i) { s.rays = i; }));
        if (s.rays) {
            rows.push_back(yes_no(say("Ombre in ray tracing", "Ray traced shadows"), say("Ogni cosa fa ombra, più sfumata lontano da chi la fa", "Everything casts a shadow, softer far from what casts it"), s.ray_shadows));
            rows.push_back(yes_no(say("Riflessi in ray tracing", "Ray traced reflections"), say("Pavimenti e metalli riflettono quello che c'è davvero intorno", "Floors and metal mirror what is really around them"), s.ray_mirrors));
            rows.push_back(yes_no(say("Luce indiretta in ray tracing", "Ray traced indirect light"), say("La luce rimbalza su pareti e oggetti, e gli angoli sono più scuri", "Light bounces off walls and objects, and corners are darker"), s.ray_light));
        }
        rows.push_back(one_of("Antialiasing", say("Toglie le scalette dai bordi", "Smooths jagged edges"), {{0, say("No", "Off")}, {2, "2x"}, {4, "4x"}, {8, "8x"}}, s.smooth));
        rows.push_back(one_of(say("Filtro anisotropico", "Anisotropic filtering"), say("Pavimenti e pareti nitidi anche in lontananza", "Keeps distant floors and walls sharp"), {{1, say("No", "Off")}, {2, "2x"}, {4, "4x"}, {8, "8x"}, {16, "16x"}}, s.aniso));
        rows.push_back(yes_no("V-Sync", say("Evita le immagini spezzate", "Prevents screen tearing"), s.vsync));
        rows.push_back(yes_no(say("Effetti speciali", "Frame buffer effects"), say("Bagliori e distorsioni", "Glow and distortions"), s.effects));
        rows.push_back(yes_no(say("Ombre", "Shadows"), s.scene_shadows ? say("Quelle del gioco. Al loro posto ci sono le ombre migliori", "Those of the game. Better shadows take their place") : "", s.shadows));
        rows.push_back(yes_no(say("Ombre sfumate", "Soft shadows"), "", s.soft));
        rows.push_back(yes_no(say("Erba", "Grass"), "", s.grass));
        rows.push_back(choice(say("Qualità delle texture", "Texture quality"), "", {say("Bassa", "Low"), say("Media", "Medium"), say("Alta", "High")}, s.textures, [&s](int i) { s.textures = i; }));
        rows.push_back(number(say("Luminosità", "Brightness"), "", s.brightness, 0, 100, 1, "%"));
    } else if (page == MODS) {
        if (mods_of != folder) mods_read();
        auto installed = [](const Mod &m) {
            const std::string id = m.id, name = m.name; const bool on = m.on;
            Row row{m.name, std::string(on ? say("Attiva, ", "On, ") : say("Disattivata, ", "Off, ")) + std::to_string(m.files.size()) + say(" file", m.files.size() == 1 ? " file" : " files"), {}, 0, false, nullptr, nullptr};
            row.buttons = {{on ? say("Disattiva", "Turn off") : say("Attiva", "Turn on"), [=] { const std::string w = mod_turn(folder, id, !on); mods_read(); if (!w.empty()) fail(w); else { message = name + (on ? say(": disattivata.", ": turned off.") : say(": attivata.", ": turned on.")); bad = false; } }},
                           {say("Elimina", "Delete"), [=] { popup = {true, say("Eliminare ", "Delete ") + name + "?", {say("No", "No"), say("Sì, elimina i suoi file", "Yes, delete its files")}, 0, 0, [=](int i) {
                               if (!i) return;
                               const std::string w = mod_remove(folder, id); mods_read();
                               if (!w.empty()) fail(w); else { message = name + say(": eliminata.", ": deleted."); bad = false; }
                           }}; }}};
            rows.push_back(row);
        };
        for (const KnownMod &k : known_mods) {
            const auto i = std::find_if(mods.begin(), mods.end(), [&](const Mod &m) { return m.id == k.id; });
            if (i != mods.end()) { installed(*i); continue; }
            Row row{k.name, italian() ? k.italian : k.english, {}, 0, false, nullptr, nullptr};
            if (waiting.mod == &k) {
                row.hint = waiting.partial ? say("Il browser scarica: ", "The browser is downloading: ") + megabytes(waiting.partial) : say("Scarica il file dalla pagina aperta: poi faccio io", "Download the file from the page: the rest is automatic");
                row.buttons = {{say("Scegli il file", "Choose file"), [&k] { choose_archive(&k); }}, {say("Annulla", "Cancel"), [] { waiting = {}; }}};
            } else row.buttons = {{say("Scarica", "Download"), [&k] { download_begin(&k); }}};
            rows.push_back(row);
        }
        for (const Mod &m : mods) if (std::none_of(known_mods.begin(), known_mods.end(), [&](const KnownMod &k) { return m.id == k.id; })) installed(m);
        rows.push_back({say("Aggiungi una mod", "Add a mod"), say("Un file zip, 7z o rar: i suoi file vanno nella cartella override", "A zip, 7z or rar file: its files go to the override folder"), {}, 0, false, nullptr, [] { choose_archive(nullptr); }});
    } else if (page == SOUND)
        rows.push_back(yes_no(say("Echi degli ambienti", "Room echoes"), say("Ogni stanza ha il suo eco, come con le schede EAX del 2003", "Each room has its own echo, as on the EAX sound cards of 2003"), s.echo));
    else if (page == CONTROLLER) {
        PadSettings &p = s.pad;
        const PadLabels labels = p.labels == PAD_AUTO ? pad_type() : PadLabels(p.labels);
        rows.push_back(flag(say("Usa il controller", "Use controller"), "", p.enabled));
        rows.push_back(choice(say("Tipo di controller", "Controller type"), say("Solo per i nomi dei tasti qui sotto", "Only changes the button names below"), {say("Automatico", "Automatic"), "Xbox", "PlayStation", "Steam"}, p.labels, [&p](int i) { p.labels = i; }));
        rows.push_back(flag(say("Tasti sullo schermo", "Buttons on the screen"), say("Accanto ad azioni e menu, quando giochi con il controller", "Next to actions and menus, while you play with the controller"), p.prompts));
        rows.push_back(number(say("Velocità della visuale", "Camera speed"), "", p.sensitivity, 20, 200, 10, "%"));
        rows.push_back(number(say("Zona morta delle levette", "Stick dead zone"), say("Più alta se il personaggio si muove da solo", "Raise it if the character moves by itself"), p.dead_zone, 0, 60, 1, "%"));
        rows.push_back(flag(say("Inverti la visuale in orizzontale", "Invert camera horizontally"), "", p.invert_x));
        rows.push_back(flag(say("Inverti la visuale in verticale", "Invert camera vertically"), say("Quando si guarda intorno in prima persona", "In first-person view"), p.invert_y));
        rows.push_back(flag(say("Scambia le levette", "Swap sticks"), "", p.swap_sticks));
        std::vector<std::string> o;
        for (int i = 0; i < pad_action_count; i++) o.push_back(italian() ? pad_actions[i].italian : pad_actions[i].english);
        const std::string shoulder = pad_label(PAD_LB, labels);
        for (int set = 0; set < 2; set++) {
            rows.push_back({set ? say("Tenendo premuto ", "While holding ") + shoulder : say("Tasti durante il gioco", "In-game buttons"),
                            set ? say("Con la levetta destra si muove anche il puntatore: ", "The right stick also moves the pointer: ") + std::string(pad_label(PAD_RT, labels)) + say(" e ", " and ") + pad_label(PAD_LT, labels) + say(" sono i tasti del mouse", " are the mouse buttons") : "", {}, 0, false, nullptr, nullptr});
            for (int b = 0; b < PAD_BUTTONS; b++) {
                if (b == PAD_LB || (set && (b == PAD_LT || b == PAD_RT))) continue;
                rows.push_back(choice(((set ? shoulder + " + " : "") + pad_label(b, labels)).c_str(), "", o, p.actions[set][b], [&p, set, b](int i) { p.actions[set][b] = i; }));
            }
        }
        rows.push_back({say("Rimetti i tasti consigliati", "Restore default buttons"), "", {}, 0, false, nullptr, [&p] { const PadSettings fresh; std::copy(&fresh.actions[0][0], &fresh.actions[0][0] + 2 * PAD_BUTTONS, &p.actions[0][0]); }});
    }
    focus = std::min(focus, int(rows.size()) - 1);
}
void change(int i, int by) {
    Row &r = rows[size_t(i)];
    if (r.options.empty() || locked()) return;
    const int n = int(r.options.size()), v = r.slider || n > 6 ? std::clamp(r.value + by, 0, n - 1) : (r.value + by + n) % n;
    r.set(v);
}
void press(int i) {
    Row r = rows[size_t(i)];
    if (locked()) return;
    if (!r.buttons.empty()) r.buttons[size_t(std::clamp(focus_button, 0, int(r.buttons.size()) - 1))].second();
    else if (r.press) r.press();
    else if (r.options.size() == 2) change(i, 1);
    else if (!r.options.empty()) popup = {true, r.label, r.options, r.value, 1e9f, r.set};
}
void show_focus() {
    if (focus < 0 || focus >= int(row_boxes.size())) return;
    const Box b = row_boxes[size_t(focus)]; const float low = float(height) - FOOT - 10;
    if (b.y < TOP + 40) scroll -= TOP + 40 - b.y; else if (b.y + b.h > low) scroll += b.y + b.h - low;
}
void go_page(int by) { page = Page((page + by + PAGES) % PAGES); if (!playing) message.clear(); scroll = 0; if (focus >= 0) focus = 0; make_rows(); while (focus >= 0 && focus + 1 < int(rows.size()) && rows[size_t(focus)].title()) focus++; }

enum Order { UP, DOWN, TO_LEFT, TO_RIGHT, OK, BACK, NEXT_PAGE, LAST_PAGE, START };
void order(Order o) {
    keys_used = true;
    if (site.mod) { if (o == BACK) site_close(); return; }
    if (working) { if (o == BACK && can_cancel) cancel = true; return; }
    if (popup.open) {
        const int n = int(popup.options.size());
        if (o == UP) popup.value = std::max(popup.value - 1, 0); else if (o == DOWN) popup.value = std::min(popup.value + 1, n - 1);
        else if (o == OK) { auto set = popup.set; const int v = popup.value; popup.open = false; set(v); return; }
        else if (o == BACK) popup.open = false;
        popup.scroll = 1e9f;        // to the one chosen
        return;
    }
    const int buttons = focus >= 0 && focus < int(rows.size()) ? int(rows[size_t(focus)].buttons.size()) : 0;
    if (buttons && (o == TO_LEFT || o == TO_RIGHT)) {
        focus_button = std::clamp(focus_button, 0, buttons - 1) + (o == TO_LEFT ? -1 : 1);
        if (focus_button < 0) { focus = -1; focus_button = 0; }
        focus_button = std::min(focus_button, buttons - 1);
        return;
    }
    focus_button = o == OK ? focus_button : 0;
    switch (o) {
        case START: play(); break;
        case NEXT_PAGE: go_page(1); break;
        case LAST_PAGE: go_page(-1); break;
        case UP: case DOWN: {
            const int by = o == UP ? -1 : 1;
            if (focus == -1) { if (by > 0 && page == PAGES - 1) focus = -2; else if (by > 0 || page > 0) go_page(by); break; }
            if (focus == -2) { if (by < 0) focus = -1; break; }
            int i = focus + by;
            while (i >= 0 && i < int(rows.size()) && rows[size_t(i)].title()) i += by;
            if (i >= 0 && i < int(rows.size())) focus = i; else if (by < 0) scroll = 0;
            break;
        }
        case TO_LEFT: if (focus >= 0) { if (rows[size_t(focus)].options.empty()) focus = -1; else change(focus, -1); } break;
        case TO_RIGHT: if (focus == -1) { focus = 0; while (focus + 1 < int(rows.size()) && rows[size_t(focus)].title()) focus++; } else if (focus >= 0) change(focus, 1); break;
        case OK: if (focus == -2) play(); else if (focus == -1) { order(TO_RIGHT); } else press(focus); break;
        case BACK: if (focus != -1) focus = -1; else leaving = true; break;
    }
    make_rows();
    show_focus();
}

// ---- The picture
void site_draw(float mx, float my) {
    const float w = float(width), h = float(height);
    text(site.mod->name, 24, 38, 30, GOLD, true);
    float at = w - 14;
    auto button = [&](const std::string &label, std::function<void()> f) {
        const float wide = std::max(text_width(label, 19) + 32, 100.0f);
        const Box o{at - wide, 20, wide, 36};
        at -= wide + 10;
        shape(o, 8, o.has(mx, my) ? GOLD : SDL_Color{52, 74, 110, 255});
        text(label, o.x + wide / 2, o.y + 18, 19, o.has(mx, my) ? INK : PALE, false, MIDDLE);
        spots.push_back({o, std::move(f)});
    };
    button(say("Annulla", "Cancel"), site_close);
    button(say("Usa il browser", "Use the browser"), [] { const KnownMod *k = site.mod; site_close(); browser_open(k); });
    if (site.downloading || !site.problem.empty()) button(site.downloading ? say("Cambia mirror", "Change mirror") : say("Riprova", "Try again"), site_mirror);
    else if (!site.direct) button(say("Indietro", "Back"), [] { site.talk.tell("back"); });
    const Box page = site.shown;
    shape(page, 0, {10, 16, 30, 235});
    if (!site.downloading) {
        const float x = w / 2, y = page.y + page.h / 2;
        if (!site.problem.empty()) { text(say("Non ci sono riuscito", "It did not work"), x, y - 20, 28, GOLD, true, MIDDLE); text(shortened(site.problem, 18, page.w - 60), x, y + 18, 18, RED, false, MIDDLE); }
        else text(site.loaded && !site.inside ? say("La pagina è in un'altra finestra", "The page is in another window") : site.direct ? say("Mi collego a ModDB...", "Connecting to ModDB...") : say("Apro la pagina...", "Opening the page..."), x, y, 24, DIM, false, MIDDLE);
        if (!site.direct) text(site.busy && site.loaded ? say("Il sito sta rispondendo...", "The site is answering...") : say("Premi un mirror: il download parte qui, e la mod si installa da sola.", "Press a mirror: the download starts here, and the mod is installed by itself."), 24, h - 27, 18, PALE);
        return;
    }
    const Box b{w / 2 - 310, h / 2 - 120, 620, 220};
    shape(b, 14, {20, 32, 54, 255}, {12, 20, 36, 255});
    text(say("Scarico la mod", "Downloading the mod"), w / 2, b.y + 40, 30, GOLD, true, MIDDLE);
    text(shortened(site.name, 19, b.w - 60), w / 2, b.y + 78, 19, PALE, false, MIDDLE);
    const float part = site.size ? std::min(float(double(site.got) / double(site.size)), 1.0f) : 0;
    const Box bar{b.x + 40, b.y + 108, b.w - 80, 14};
    shape(bar, 7, {50, 64, 90, 255});
    if (site.size) { if (part > 0) shape({bar.x, bar.y, std::max(bar.w * part, 14.0f), bar.h}, 7, GOLD); }
    else { const float t = std::fabs(float(SDL_GetTicks() % 3000) / 1500 - 1); shape({bar.x + (bar.w - 90) * t, bar.y, 90, bar.h}, 7, GOLD); }        // of unknown size
    u64 speed = 0;
    if (site.past.size() > 1) { const auto &first = site.past.front(), &last = site.past.back(); if (last.first > first.first && last.second >= first.second) speed = (last.second - first.second) * 1000 / (last.first - first.first); }
    auto tenths = [](u64 n) { return n >> 30 ? std::to_string(n >> 30) + "." + std::to_string((n >> 20) % 1024 * 10 / 1024) + " GB" : std::to_string(n >> 20) + "." + std::to_string((n >> 10) % 1024 * 10 / 1024) + " MB"; };
    text(tenths(site.got) + (site.size ? say(" di ", " of ") + tenths(site.size) : ""), bar.x, b.y + 150, 19, PALE);
    if (site.size) text(std::to_string(int(part * 100)) + "%", w / 2, b.y + 150, 19, GOLD, false, MIDDLE);
    text(tenths(speed) + "/s", bar.x + bar.w, b.y + 150, 19, PALE, false, RIGHT);
    if (site.size && speed && site.got < site.size) {
        const u64 s = (site.size - site.got) / speed + 1;
        text(s < 60 ? say("Meno di un minuto", "Less than a minute") : s < 3600 ? say("Circa ", "About ") + std::to_string((s + 30) / 60) + say(" min", " min") : say("Circa ", "About ") + std::to_string(s / 3600) + " h " + std::to_string(s % 3600 / 60) + " min", w / 2, b.y + 186, 18, DIM, false, MIDDLE);
    }
}
void draw(float mx, float my) {
    spots.clear(); row_boxes.clear();
    const float w = float(width), h = float(height);
    shape({-20, -20, w + 40, h + 40}, 0, {10, 16, 30, 255}, {3, 5, 11, 255});
    if (!back.bits.empty()) {
        const float need = std::max(w * scale, h * scale * float(back.w) / (float(back.h) * 0.74f));     // below there is only small print
        picture_size(back, int(need));
        const int bh = back.h * back.made / back.w;
        SDL_Rect to{int(w * scale - need) / 2, 0, back.made, bh};
        SDL_RenderCopy(renderer, back.texture, nullptr, &to);
        veil({4, 8, 18, 185});
    }
    if (site.mod) { site_draw(mx, my); return; }
    shape({-20, -20, SIDE + 20, h + 40}, 0, {6, 11, 22, 215});
    shape({SIDE - 1, 0, 1.5f, h}, 0, {222, 180, 112, 0}, {222, 180, 112, 130});

    // The left side
    picture_size(logo, int(340 * scale));        // its sides are empty
    if (logo.texture) { SDL_Rect to{int((SIDE - 340) / 2 * scale), int(8 * scale), logo.made, logo.h * logo.made / logo.w}; SDL_RenderCopy(renderer, logo.texture, nullptr, &to); }
    const char *const names[] = {say("Gioco", "Game"), "Video", say("Suono", "Sound"), "Controller", say("Mod", "Mods")};
    const bool free = !popup.open && !working;
    for (int i = 0; i < PAGES; i++) {
        const Box b{24, 168 + 56 * float(i), SIDE - 48, 46};
        const bool on = page == i, over = free && b.has(mx, my);
        if (on) shape(b, 8, LIT); else if (over) shape(b, 8, CARD);
        if (on) shape({b.x, b.y + 9, 4, b.h - 18}, 2, GOLD);
        if (on && focus == -1 && keys_used && free) { shape({b.x, b.y + b.h - 2, b.w, 2}, 1, GOLD); }
        text(names[i], b.x + 22, b.y + b.h / 2, 24, on ? GOLD : PALE, true);
        if (free) spots.push_back({b, [i] { page = Page(i); scroll = 0; focus = -1; if (!playing) message.clear(); }});
    }
    const Box start{24, h - 92, SIDE - 48, 64};
    text(std::string(say("Versione ", "Version ")) + VERSION, SIDE / 2, start.y - 18, 16, DIM, false, MIDDLE);
    if (const Release news = update_found(); !news.version.empty() && !playing) {
        const Box b{start.x, start.y - 70, start.w, 34};
        shape(b, 8, free && b.has(mx, my) ? LIT : CARD);
        text(say("Nuova versione: ", "New version: ") + news.version, SIDE / 2, b.y + b.h / 2, 18, GOLD, false, MIDDLE);
        if (free) spots.push_back({b, update_show});
    }
    const bool over = free && !playing && (start.has(mx, my) || (focus == -2 && keys_used));
    if (over) shape({start.x - 3, start.y - 3, start.w + 6, start.h + 6}, 12, {255, 226, 170, 120});
    if (playing) shape(start, 10, LIT); else shape(start, 10, over ? SDL_Color{246, 208, 138, 255} : GOLD, {168, 122, 62, 255});
    text(playing ? say("IN GIOCO", "RUNNING") : say("GIOCA", "PLAY"), start.x + start.w / 2, start.y + start.h / 2, playing ? 28 : 34, playing ? GOLD : INK, true, MIDDLE);
    if (free) spots.push_back({start, play});

    // The rows
    const float left = SIDE + 34, room = w - left - 34, low = h - FOOT;
    make_rows();
    auto row_height = [&](const Row &r) { return r.title() && page == CONTROLLER ? 58.0f : r.hint.empty() ? 50.0f : 62.0f; };
    content = 0;
    for (const Row &r : rows) content += row_height(r) + 8;
    scroll = std::clamp(scroll, 0.0f, std::max(content - (low - TOP), 0.0f));
    const SDL_Rect clip{int(SIDE * scale), int((TOP - 8) * scale), int((w - SIDE) * scale), int((low - TOP + 8) * scale)};
    SDL_RenderSetClipRect(renderer, &clip);
    float y = TOP - scroll;
    const bool inside = free && my >= TOP - 8 && my < low;
    for (size_t i = 0; i < rows.size(); i++) {
        const Row &r = rows[i];
        const Box b{left, y, room, row_height(r)};
        y += b.h + 8;
        row_boxes.push_back(b);
        if (b.y > low || b.y + b.h < TOP - 8) continue;
        const float middle = b.y + b.h / 2, up = r.hint.empty() ? middle : b.y + 22, down = b.y + 44;
        const bool title = r.title() && page == CONTROLLER, chosen_now = focus == int(i) && keys_used && free;
        if (!title) shape(b, 9, (inside && b.has(mx, my) && !r.title()) || chosen_now ? LIT : CARD);
        if (chosen_now) shape({b.x, b.y + 10, 4, b.h - 20}, 2, GOLD);
        text(r.label, b.x + (title ? 4 : 20), title && !r.hint.empty() ? b.y + 20 : title ? b.y + 34 : up, title ? 23 : 22, title ? GOLD : PALE, title);
        float value_room = 290;
        if (!r.buttons.empty()) {
            float at = b.x + b.w - 14;
            const int row = int(i);
            for (size_t k = r.buttons.size(); k--;) {
                const float wide = std::max(text_width(r.buttons[k].first, 19) + 32, 100.0f);
                const Box o{at - wide, middle - 18, wide, 36};
                at -= wide + 10;
                const bool lit = (inside && o.has(mx, my)) || (chosen_now && focus_button == int(k));
                shape(o, 8, lit ? GOLD : SDL_Color{52, 74, 110, 255});
                text(r.buttons[k].first, o.x + wide / 2, middle, 19, lit ? INK : PALE, false, MIDDLE);
                if (inside) spots.push_back({o, [row, k] { focus = row; focus_button = int(k); press(row); }});
            }
            value_room = b.x + b.w - at;
        }
        if (!r.hint.empty()) text(shortened(r.hint, 17, b.w - 40 - (!r.buttons.empty() ? value_room : r.options.empty() ? r.press ? 40 : 0 : value_room - 20)), b.x + (title ? 4 : 20), title ? b.y + 44 : down, 17, DIM);
        if (r.press) { arrow(b.x + b.w - 26, middle, 7, 1, GOLD); if (inside) { const int n = int(i); spots.push_back({b, [n] { focus = n; press(n); }}); } }
        if (r.options.empty()) continue;
        const int n = int(i);
        const float right = b.x + b.w - 14, from = right - value_room + 14, centre = (from + right) / 2;
        const Box less{from, b.y, 36, b.h}, more{right - 36, b.y, 36, b.h}, all{from + 36, b.y, right - from - 72, b.h};
        const bool first = (r.slider || r.options.size() > 6) && r.value == 0, last = (r.slider || r.options.size() > 6) && r.value == int(r.options.size()) - 1;
        arrow(less.x + 18, middle, 7, -1, first ? SDL_Color{70, 84, 106, 255} : GOLD); arrow(more.x + 18, middle, 7, 1, last ? SDL_Color{70, 84, 106, 255} : GOLD);
        if (r.slider) {
            const float part = float(r.value) / float(std::max(r.options.size() - 1, size_t(1)));
            const Box bar{all.x + 6, middle + 9, all.w - 12, 5};
            shape(bar, 3, {60, 76, 104, 255}); if (part > 0) shape({bar.x, bar.y, bar.w * part, bar.h}, 3, GOLD);
            shape({bar.x + bar.w * part - 7, bar.y - 4.5f, 14, 14}, 7, PALE);
            text(r.options[size_t(r.value)], centre, middle - 9, 20, PALE, false, MIDDLE);
        } else text(r.options[size_t(r.value)], centre, middle, 20, PALE, false, MIDDLE);
        if (inside) {
            spots.push_back({less, [n] { focus = n; change(n, -1); }}); spots.push_back({more, [n] { focus = n; change(n, 1); }});
            if (!r.slider) spots.push_back({all, [n] { focus = n; press(n); }});
        }
    }
    SDL_RenderSetClipRect(renderer, nullptr);
    if (content > low - TOP) {
        const float part = (low - TOP) / content, at = scroll / content;
        shape({w - 14, TOP + at * (low - TOP), 5, part * (low - TOP)}, 3, {222, 180, 112, 150});
    }
    text(names[page], left, 52, 36, GOLD, true);
    if (page == CONTROLLER) {
        const std::string name = pad_name();
        text(name.empty() ? say("Nessun controller collegato", "No controller connected") : name, w - 34, 54, 18, name.empty() ? DIM : PALE, false, RIGHT);
    }
    // The foot: a message, or what buttons do
    if (!message.empty()) { float at = h - 46; const auto all = lines(message, 19, room); at -= float(all.size() - 1) * 11; for (const auto &l : all) { text(l, left, at, 19, bad ? RED : PALE); at += 22; } }
    else {
        const bool sony = (chosen.pad.labels == PAD_AUTO ? pad_type() : chosen.pad.labels) == PAD_PLAYSTATION, pad = !pad_name().empty();
        text(pad ? (std::string(sony ? "L1 / R1" : "LB / RB") + say(": pagina     ", ": page     ") + (sony ? say("Croce", "Cross") : "A") + say(": scegli     ", ": choose     ") + (sony ? say("Cerchio", "Circle") : "B") + say(": indietro     ", ": back     ") + (sony ? "Options" : "Menu") + say(": gioca", ": play"))
                 : say("Frecce: scegli e cambia     Invio: apri     Tab: pagina     Esc: indietro", "Arrows: choose and change     Enter: open     Tab: page     Esc: back"), left, h - 40, 17, DIM);
    }

    if (popup.open) {
        veil({0, 0, 0, 150});
        const float line = 42, wide = popup.notes.empty() ? 460 : 720;
        std::vector<std::string> notes;
        for (const std::string &n : popup.notes) for (const std::string &l : lines(n, 18, wide - 48)) notes.push_back(l);
        const size_t fit = size_t(std::max((h - 190 - float(popup.options.size()) * line) / 23, 1.0f));
        if (notes.size() > fit) { notes.resize(fit); notes.back() = "..."; }
        const float above = notes.empty() ? 0 : float(notes.size()) * 23 + 14;
        const float most = std::min(float(popup.options.size()) * line, h - 190 - above);
        const Box b{w / 2 - wide / 2, (h - most - above - 76) / 2, wide, most + above + 76}, list{b.x + 12, b.y + 60 + above, b.w - 24, most};
        shape(b, 14, {20, 32, 54, 255}, {12, 20, 36, 255});
        text(shortened(popup.title, 23, b.w - 48), b.x + 24, b.y + 32, 23, GOLD);
        for (size_t i = 0; i < notes.size(); i++) text(notes[i], b.x + 24, b.y + 68 + float(i) * 23, 18, PALE);
        const float whole = float(popup.options.size()) * line;
        if (popup.scroll > 1e8f) popup.scroll = float(popup.value) * line - most / 2 + line / 2;
        popup.scroll = std::clamp(popup.scroll, 0.0f, std::max(whole - most, 0.0f));
        const SDL_Rect inner{int(list.x * scale), int(list.y * scale), int(list.w * scale), int(list.h * scale)};
        SDL_RenderSetClipRect(renderer, &inner);
        for (size_t i = 0; i < popup.options.size(); i++) {
            const Box o{list.x, list.y + float(i) * line - popup.scroll, list.w - 10, line - 4};
            if (o.y > list.y + list.h || o.y + o.h < list.y) continue;
            const bool lit = o.has(mx, my) && list.has(mx, my);
            if (lit || int(i) == popup.value) shape(o, 7, LIT);
            text(shortened(popup.options[i], 21, o.w - 28), o.x + 16, o.y + o.h / 2, 21, int(i) == popup.value ? GOLD : PALE);
            if (list.has(mx, my)) spots.push_back({o, [i] { auto set = popup.set; popup.open = false; set(int(i)); }});
        }
        SDL_RenderSetClipRect(renderer, nullptr);
        if (whole > most) shape({b.x + b.w - 14, list.y + popup.scroll / whole * most, 5, most / whole * most}, 3, {222, 180, 112, 150});
    }
    if (working == 2) {
        veil({0, 0, 0, 170});
        const Box b{w / 2 - 270, h / 2 - 90, 540, 180};
        shape(b, 14, {20, 32, 54, 255}, {12, 20, 36, 255});
        int n; { std::lock_guard<std::mutex> g(lock); n = percent; }
        text(doing, w / 2, b.y + 44, 30, GOLD, true, MIDDLE);
        text(shortened(doing_more, 19, b.w - 40), w / 2, b.y + 84, 19, PALE, false, MIDDLE);
        const Box bar{b.x + 40, b.y + 118, b.w - 80, 12};
        shape(bar, 6, {50, 64, 90, 255}); if (n) shape({bar.x, bar.y, bar.w * float(n) / 100, bar.h}, 6, GOLD);
        text(std::to_string(n) + "%", w / 2, b.y + 152, 18, DIM, false, MIDDLE);
        if (can_cancel) {
            const Box o{w / 2 - 70, b.y + b.h + 14, 140, 38};
            shape(o, 8, o.has(mx, my) ? LIT : CARD);
            text(cancel ? "..." : say("Annulla", "Cancel"), w / 2, o.y + o.h / 2, 20, GOLD, false, MIDDLE);
            spots.push_back({o, [] { cancel = true; }});
        }
    }
}
}

int prepare_game(const std::string &where, const std::string &program) {
    auto say_no = [](int code, const char *why) { printf("%s\n", why); fflush(stdout); return code; };
    folder = where;
    if (!is_game(folder)) return say_no(15, "The game is not in this folder: chitin.key is missing.");
    const std::string p = converter(), exe = program.empty() ? game_program() : program;
    if (p.empty()) return say_no(1, "This package has no tools to make kotor.img.");
    if (exe.empty()) return say_no(15, "There is no swkotor.exe in the game folder.");
    report = fopen((user_place() + "converter.log").c_str(), "w");
    const int code = run_program({python(p), "-I", p + "tools/prepare.py", exe, user_place()}, [](const std::string &l) {
        if (report) { fprintf(report, "%s\n", l.c_str()); fflush(report); }
        int n = 0;
        if (std::sscanf(l.c_str(), "@ %d", &n) == 1) { printf("progress %d.%02d Converting swkotor.exe\n", n / 100, n % 100); fflush(stdout); }
    });
    if (report) fclose(report);
    if (code == 3) return say_no(13, "The Steam swkotor.exe is encrypted and cannot be converted: the GOG 1.03 one is needed.");
    if (code == 4) return say_no(14, "This is not the GOG 1.03 swkotor.exe, the only one that can be converted.");
    if (code) return say_no(1, "The conversion failed: see converter.log.");
    files_start(folder.c_str(), reforged_places());
    if (setting(OUR_SETTINGS, OUR_PART, "Launcher").empty())        // as the first time in our launcher: the echo on
        if (settings_change(GAME_SETTINGS, SOUND_PART, {{"EAX", "3"}, {"Force Software", "0"}})) settings_change(OUR_SETTINGS, OUR_PART, {{"Launcher", "1"}});
    return 0;
}

void launcher(std::string first, bool mods) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) { stop("SDL: %s", SDL_GetError()); }
    pad_start();
    folder = first;
    if (mods) page = MODS;
    stbtt_InitFont(&fonts[0].info, font_text, 0); stbtt_InitFont(&fonts[1].info, font_title, 0); stbtt_InitFont(&cyrillic, font_cyrillic, 0);
    picture_load(logo, logo_png, size_t(logo_png_end - logo_png));
    for (const std::string &place : reforged_places()) if (back.bits.empty())
        if (FILE *f = fopen((place + "/splash.jpg").c_str(), "rb")) {
            std::vector<u8> all; u8 part[65536];
            for (size_t n; (n = fread(part, 1, sizeof part, f)) > 0;) all.insert(all.end(), part, part + n);
            fclose(f);
            picture_load(back, all.data(), all.size());
        }
    SDL_Rect room{0, 0, 1280, 720};
    SDL_GetDisplayUsableBounds(0, &room);
    float size = std::max(1.0f, std::min(float(room.w) * 0.62f / 1120, float(room.h) * 0.7f / 700));     // about two thirds of the screen
    size = std::min({size, float(room.w) / 1120, float(room.h) / 700});
    window = SDL_CreateWindow("KOTOR Reforged", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, int(1120 * size), int(700 * size), SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    renderer = window ? SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC) : nullptr;
    if (window && !renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer) stop("no launcher: %s", SDL_GetError());
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetWindowMinimumSize(window, 800, 500);
    Picture small;
    picture_load(small, icon_png, size_t(icon_png_end - icon_png));
    if (SDL_Surface *icon = small.bits.empty() ? nullptr : SDL_CreateRGBSurfaceWithFormatFrom(small.bits.data(), small.w, small.h, 32, small.w * 4, SDL_PIXELFORMAT_ABGR8888)) { SDL_SetWindowIcon(window, icon); SDL_FreeSurface(icon); }
    if (is_game(folder)) settings_open();
    if (update_allowed()) { update_clean(); if (look_for_updates()) update_begin(true); }
    make_rows();
    PadState before; Order repeating = UP; u32 again = 0;
    float mx = -1, my = -1; int still = 0, held = -1;       // held: the slider that the mouse moves
    while (!leaving) {
        SDL_Event e;
        const bool was_playing = playing;
        bool fresh = SDL_WaitEventTimeout(&e, playing ? 250 : still > 3 ? 33 : 8);
        const bool idle = playing && !fresh;    // the game needs the computer more than this window
        still = fresh ? 0 : still + 1;
        int ww, wh, pw, ph;
        SDL_GetWindowSize(window, &ww, &wh); SDL_GetRendererOutputSize(renderer, &pw, &ph);
        for (; fresh; fresh = SDL_PollEvent(&e)) switch (e.type) {
            case SDL_QUIT: if (site.mod) site_close(); if (working != 2) leaving = true; else if (can_cancel) cancel = true; break;
            case SDL_KEYDOWN: switch (e.key.keysym.sym) {
                case SDLK_UP: order(UP); break; case SDLK_DOWN: order(DOWN); break; case SDLK_LEFT: order(TO_LEFT); break; case SDLK_RIGHT: order(TO_RIGHT); break;
                case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: order(OK); break; case SDLK_ESCAPE: order(BACK); break;
                case SDLK_TAB: order(e.key.keysym.mod & KMOD_SHIFT ? LAST_PAGE : NEXT_PAGE); break;
                default: break;
            } break;
            case SDL_MOUSEMOTION: case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP: {
                const bool button = e.type != SDL_MOUSEMOTION, down = e.type == SDL_MOUSEBUTTONDOWN;
                mx = float(button ? e.button.x : e.motion.x) * float(pw) / float(ww) / scale; my = float(button ? e.button.y : e.motion.y) * float(ph) / float(wh) / scale;
                keys_used = false;
                if (button && e.button.button != SDL_BUTTON_LEFT) break;
                if (button) held = -1;
                if (down && !popup.open && !working && !site.mod && my >= TOP - 8 && my < float(height) - FOOT)
                    for (size_t i = 0; i < row_boxes.size() && i < rows.size(); i++)
                        if (rows[i].slider && row_boxes[i].has(mx, my) && mx > row_boxes[i].x + row_boxes[i].w - 14 - 240 && mx < row_boxes[i].x + row_boxes[i].w - 14 - 36) held = int(i);
                if (held >= 0 && held < int(rows.size())) {
                    const Row &r = rows[size_t(held)];
                    const float right = row_boxes[size_t(held)].x + row_boxes[size_t(held)].w - 14, from = right - 276 + 42, to = right - 42;
                    if (!locked()) r.set(std::clamp(int(std::round((mx - from) / (to - from) * float(r.options.size() - 1))), 0, int(r.options.size()) - 1));
                    make_rows();
                } else if (down) {
                    for (auto i = spots.rbegin(); i != spots.rend(); ++i) if (i->first.has(mx, my)) { auto f = i->second; f(); make_rows(); break; }
                }
                break;
            }
            case SDL_MOUSEWHEEL: (popup.open ? popup.scroll : scroll) -= float(e.wheel.y) * 60; break;
            case SDL_RENDER_TARGETS_RESET: case SDL_RENDER_DEVICE_RESET:
                for (Font &f : fonts) f.made.clear();
                logo.texture = back.texture = nullptr; logo.made = back.made = 0;
                break;
            default: break;
        }
        // The controller
        const PadState now = pad_read();
        auto went = [&](int b) { return now.button[b] && !before.button[b]; };
        if (went(PAD_A)) order(OK);
        if (went(PAD_B)) order(BACK);
        if (went(PAD_LB)) order(LAST_PAGE);
        if (went(PAD_RB)) order(NEXT_PAGE);
        if (went(PAD_START)) order(START);
        auto way = [](const PadState &s) { return s.button[PAD_UP] || s.left[1] < -0.6f ? UP : s.button[PAD_DOWN] || s.left[1] > 0.6f ? DOWN : s.button[PAD_LEFT] || s.left[0] < -0.6f ? TO_LEFT : s.button[PAD_RIGHT] || s.left[0] > 0.6f ? TO_RIGHT : OK; };
        const Order w = way(now); const u32 time = SDL_GetTicks();
        if (w != OK && w != way(before)) { order(w); repeating = w; again = time + 400; }
        else if (w != OK && w == repeating && i32(time - again) >= 0) { order(w); again = time + 90; }
        if (now.connected && std::fabs(now.right[1]) > 0.25f) (popup.open ? popup.scroll : scroll) += now.right[1] * 14;
        before = now;

        work_done(); game_closed(); downloads_look(); site_look();
        if (idle && playing == was_playing) continue;
        const float fitting = std::min(float(pw) / 1120, float(ph) / 700);
        if (std::fabs(fitting - scale) > 0.001f) { scale = std::max(fitting, 0.4f); for (Font &f : fonts) { for (auto &g : f.made) if (g.second.texture) SDL_DestroyTexture(g.second.texture); f.made.clear(); } }
        width = int(float(pw) / scale); height = int(float(ph) / scale);
        if (keys_used) mx = my = -1;            // until the mouse moves again
        draw(mx, my);
        SDL_RenderPresent(renderer);
    }
    SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window);
    SDL_Quit();
    if (restarting && !update_restart()) fprintf(stderr, "the new version does not start: the old one is there again\n");
    while (playing && !played) SDL_Delay(200);      // Steam, Proton and the AppImage end with this program, and the game must not
}
