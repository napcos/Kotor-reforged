// Shadows, ambient occlusion and ray tracing in the advanced graphics options of the game, and the format of the picture in the graphics options. The first panel has six rows, made by the original from its own file;
// ours are six more, copies of rows of that file with other words, so they look like the rest whatever file there is.
#include "menu.hpp"
#include "display.hpp"
#include "files.hpp"
#include "hud.hpp"
#include "menus.hpp"
#include "rays.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <strings.h>
#include <vector>

namespace {
// Places in the original
constexpr u32 HUD_TABLE = 0x753f50, PANEL_TABLE = 0x7584a0, PANEL_SIZE = 0x2338, NEW = 0x6fa7e6, MAKE_PANEL = 0x6e16e0, SHOW_PANEL = 0x40bc70, SOUND = 0x40a140;
constexpr u32 MAKE_BUTTON = 0x41c0f0, MAKE_BOX = 0x41ca30, BOX_TABLE = 0x758258, LOAD = 0x40b930, LIST_ADD = 0x671c00, ON = 0x41ab20;
constexpr u32 STRING = 0x5e5a90, STRING_END = 0x5e5c20, STRING_SET = 0x5e5c50, STRING_WORDS = 0x5e5670, MEASURE = 0x414e90, DESCRIBE = 0x6df390, DEFAULTS = 0x6e0470, CANCEL = 0x6ddb80;
constexpr u32 BUTTON_SIZE = 0x1c4, BOX_SIZE = 0x2b4, BUTTON_TEXT = 0x16c, BOX_STATE = 0x1c8, FLAGS = 0x44, SHOWN = 2, ENABLED = 8, DOWN = 0x4c, DESCRIPTION = 0x14c, DEFAULT_BUTTON = 0x1f88, CANCEL_BUTTON = 0x214c;
enum { HOVER = 0, PRESS = 0x27 };

enum { SHADE, SHADE_LESS, SHADE_MORE, CORNERS, CORNERS_LESS, CORNERS_MORE, QUALITY, LESS, MORE, SHADOWS, MIRRORS, LIGHT, PARTS };     // a level has its name, and an arrow on each side
struct Rows { u32 panel = 0, part[PARTS] = {}, table = 0; RaySettings before; ShadeSettings shade_before; } rows;
struct { u32 panel = 0, button = 0, table = 0; } shape;         // the format, in the graphics options
const Extent *place;            // for the part that is being made

// ---- Words, in the language of the game: Italian, or English
}
bool game_italian() {
    static const bool italian = [] {
        FILE *f = fopen(host_path(".\\dialog.tlk").c_str(), "rb");
        u32 h[3] = {};
        const bool good = f && fread(h, 4, 3, f) == 3;
        if (f) fclose(f);
        return good && h[2] == 3;
    }();
    return italian;
}
// The translations into Russian say that they are in English, as the original, so the texts themselves tell: in Cyrillic
// nearly every letter is in the upper half of the code page, in western Europe only the few with an accent
bool game_cyrillic() {
    static const bool cyrillic = [] {
        FILE *f = fopen(host_path(".\\dialog.tlk").c_str(), "rb");
        u32 h[5] = {};
        size_t upper = 0, latin = 0;
        if (f && fread(h, 4, 5, f) == 5 && !fseek(f, long(h[4]), SEEK_SET)) {
            std::vector<u8> part(1 << 16);
            while (const size_t n = fread(part.data(), 1, part.size(), f))
                for (size_t i = 0; i < n; i++) { const u8 c = part[i]; if (c >= 0xc0) upper++; else if ((c | 32) >= 'a' && (c | 32) <= 'z') latin++; }
        }
        if (f) fclose(f);
        const bool is = upper * 3 > latin;              // a translation can be unfinished
        if (is) note("the texts of the game are in Cyrillic letters");
        return is;
    }();
    return cyrillic;
}
u32 game_letter(u8 c) {
    static const u16 west[32] = {0x20ac, 0, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0, 0x17d, 0, 0, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0, 0x17e, 0x178};
    static const u16 east[64] = {
        0x402, 0x403, 0x201a, 0x453, 0x201e, 0x2026, 0x2020, 0x2021, 0x20ac, 0x2030, 0x409, 0x2039, 0x40a, 0x40c, 0x40b, 0x40f, 0x452, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0, 0x2122, 0x459, 0x203a, 0x45a, 0x45c, 0x45b, 0x45f,
        0xa0, 0x40e, 0x45e, 0x408, 0xa4, 0x490, 0xa6, 0xa7, 0x401, 0xa9, 0x404, 0xab, 0xac, 0xad, 0xae, 0x407, 0xb0, 0xb1, 0x406, 0x456, 0x491, 0xb5, 0xb6, 0xb7, 0x451, 0x2116, 0x454, 0xbb, 0x458, 0x405, 0x455, 0x457};
    if (c < 0x80) return c;
    if (game_cyrillic()) return c >= 0xc0 ? 0x410u + (c - 0xc0u) : east[c - 0x80];
    return c < 0xa0 ? west[c - 0x80] : c;
}
u8 game_byte(u32 letter) {
    if (letter < 0x80) return u8(letter);
    for (int c = 0x80; c < 256; c++) if (game_letter(u8(c)) == letter) return u8(c);
    return 0;
}
namespace {
const char *say(const char *it, const char *en) { return game_italian() ? it : en; }
struct Words {                  // a string of the game
    u32 at_, letters;
    explicit Words(const std::string &s) {
        std::string one;        // the game has one byte for a letter
        for (size_t i = 0; i < s.size(); i++) if ((s[i] & 0xe0) == 0xc0 && i + 1 < s.size()) { one += char((s[i] & 3) << 6 | (s[i + 1] & 63)); i++; } else one += s[i];
        letters = guest_alloc(u32(one.size()) + 1); std::memcpy(at(letters), one.c_str(), one.size() + 1);
        at_ = guest_alloc(16);
        call_method(guest_function(STRING), at_, letters);
    }
    ~Words() { call_method(guest_function(STRING_END), at_); guest_free(at_); guest_free(letters); }
    Words(const Words &) = delete; Words &operator=(const Words &) = delete;
};
// By its place in the table of the object, where the functions already are the converted ones
template <class... A> u32 method(u32 object, u32 offset, A... a) { return u32(call_method(*at<u32>(*at<u32>(object) + offset), object, a...)); }
void write_text(u32 text, const std::string &s) {
    { Words w(s); call_method(guest_function(STRING_SET), text, w.at_); }
    const u32 shown = *at<u32>(text + 0x50);
    if (!shown) return;
    if (const u32 letters = *at<u32>(shown + 0x14)) method(letters, 0x18, u32(call_method(guest_function(STRING_WORDS), text)));
    call_method(guest_function(MEASURE), shown);
}
void write(u32 part, const std::string &s) { write_text(part + BUTTON_TEXT, s); }
void enable(u32 part, bool yes) { if (((*at<u32>(part + FLAGS) & ENABLED) != 0) != yes) method(part, 0x88, u32(yes)); }

void refresh() {
    const RaySettings &s = ray_settings();
    const ShadeSettings &d = shade_settings();
    const bool can = rays_possible(), on = can && s.quality;
    using Names = const char *const[4];
    const Names shadows{say("No", "Off"), say("Basse", "Low"), say("Medie", "Medium"), say("Alte", "High")}, corners{say("No", "Off"), say("Bassa", "Low"), say("Media", "Medium"), say("Alta", "High")},
        rays{say("No", "Off"), say("Basso", "Low"), say("Medio", "Medium"), say("Alto", "High")};
    auto shown = [](u32 part, bool yes) { u32 &f = *at<u32>(part + FLAGS); f = yes ? f | SHOWN : f & ~SHOWN; };
    auto level = [&](int n, const char *name, const Names &names, int value, bool possible) {
        write(rows.part[n], std::string(name) + names[value]);
        shown(rows.part[n + 1], possible && value > 0); shown(rows.part[n + 2], possible && value < 3);
    };
    level(SHADE, say("Ombre migliori: ", "Better shadows: "), shadows, d.shadows, true);
    level(CORNERS, say("Occlusione: ", "Occlusion: "), corners, d.corners, true);
    level(QUALITY, "Ray tracing: ", rays, can ? s.quality : 0, can);
    auto box = [&](int n, int value) { u32 &f = *at<u32>(rows.part[n] + BOX_STATE); f = (f & ~1u) | u32(on && value); enable(rows.part[n], on); };
    box(SHADOWS, s.shadows); box(MIRRORS, s.mirrors); box(LIGHT, s.around);
}

// ---- What the parts do. Each is called with the panel, and the part that was used
int part_of(u32 part) { return int(std::find(rows.part, rows.part + PARTS, part) - rows.part); }
void done(Guest &g) { g.eip = *at<u32>(g.esp); g.esp += 8; }
void hover(Guest &g) {
    const int n = part_of(at<u32>(g.esp)[1]);
    const std::string help = n <= SHADE_MORE ? say("Ombre migliori: personaggi e oggetti fanno un'ombra morbida, più sfumata lontano da chi la fa. Prendono il posto delle ombre del gioco e vanno su ogni scheda video.\n\nCon le ombre in ray tracing accese contano quelle.\n\nSe il gioco rallenta, scegli Basse.",
                                                       "Better shadows: characters and things cast a soft shadow, softer far from what casts it. They take the place of the shadows of the game and work on every graphics card.\n\nWhen ray traced shadows are on, those are used.\n\nIf the game slows down, choose Low.")
        : n <= CORNERS_MORE ? say("Occlusione ambientale: angoli, fessure e punti di contatto sono più scuri, come nella realtà. Va su ogni scheda video.\n\nCon la luce indiretta in ray tracing accesa conta quella.\n\nSe il gioco rallenta, scegli Bassa.",
                                  "Ambient occlusion: corners, gaps and places where things touch are darker, as in reality. It works on every graphics card.\n\nWhen ray traced indirect light is on, that is used.\n\nIf the game slows down, choose Low.")
        : !rays_possible() ? say("Il ray tracing non è disponibile: serve una scheda video che lo abbia, come GeForce RTX, Radeon RX 6000, Arc o più recenti, con i driver aggiornati.",
                                                     "Ray tracing is not available: it needs a graphics card that has it, such as GeForce RTX, Radeon RX 6000, Arc or newer, with recent drivers.")
        : n == SHADOWS ? say("Ombre in ray tracing: ogni cosa fa ombra, più sfumata lontano da chi la fa. Prendono il posto delle ombre del gioco.", "Ray traced shadows: everything casts a shadow, softer far from what casts it. They take the place of the shadows of the game.")
        : n == MIRRORS ? say("Riflessi in ray tracing: pavimenti e metalli riflettono quello che c'è davvero intorno.", "Ray traced reflections: floors and metal mirror what is really around them.")
        : n == LIGHT ? say("Luce indiretta in ray tracing: la luce rimbalza su pareti e oggetti, e gli angoli sono più scuri.", "Ray traced indirect light: light bounces off walls and objects, and corners are darker.")
        : say("Ray tracing: ombre, riflessi e luce calcolati con raggi veri.\n\nBasso: luce e ombre a metà risoluzione.\n\nMedio: a risoluzione piena.\n\nAlto: con più raggi, più pulito ma più pesante.\n\nSe il gioco rallenta, abbassa questa opzione per prima.",
              "Ray tracing: shadows, reflections and light made with real rays.\n\nLow: light and shadows at half the resolution.\n\nMedium: at full resolution.\n\nHigh: with more rays, cleaner but slower.\n\nIf the game slows down, lower this option first.");
    if (n < PARTS) {
        write_text(rows.panel + DESCRIPTION, help);
        call_method(guest_function(DESCRIBE), rows.panel, ~0u);     // no number of a text: what is there stays
    }
    done(g);
}
void press(Guest &g) {
    const int n = part_of(at<u32>(g.esp)[1]);
    if (n < PARTS && *at<u32>(rows.part[n] + DOWN)) {
        // The name goes round, the arrows stop at the ends
        auto level = [&](int first, int &v) { v = n == first ? (v + 1) % 4 : std::clamp(v + (n == first + 1 ? -1 : 1), 0, 3); };
        RaySettings s = ray_settings();
        ShadeSettings d = shade_settings();
        bool done_ = true;
        if (n < QUALITY) { if (n < CORNERS) level(SHADE, d.shadows); else level(CORNERS, d.corners); shade_settings_change(d); }
        else if (rays_possible() && (s.quality || n <= MORE)) {
            if (n <= MORE) level(QUALITY, s.quality);
            else if (n == SHADOWS) s.shadows = !s.shadows; else if (n == MIRRORS) s.mirrors = !s.mirrors; else s.around = !s.around;
            ray_settings_change(s);
        } else done_ = false;
        if (done_) call_method(guest_function(SOUND), *at<u32>(rows.panel + 0x18), 1u);
    }
    if (n < PARTS) refresh();
    done(g);
}
void go_on(Guest &g, u32 function) { g.eip = guest_function(function); }
void defaults(Guest &g) { if (rows.panel) { ray_settings_change(RaySettings{}); shade_settings_change(ShadeSettings{}); refresh(); } go_on(g, DEFAULTS); }
void cancel(Guest &g) { if (rows.panel) { ray_settings_change(rows.before); shade_settings_change(rows.shade_before); } go_on(g, CANCEL); }
void panel_end(Guest &g) {      // the first of the functions of the panel: our parts go before it does
    if (rows.panel == g.ecx) {
        const u32 panel = g.ecx, table = rows.table;
        for (u32 p : rows.part) if (p) method(p, 0, 1u);
        *at<u32>(panel) = PANEL_TABLE;
        guest_free(table);
        rows = {};
        g.ecx = panel;
    }
    g.eip = *at<u32>(PANEL_TABLE);
}
u32 address(const char *name, Handler h) { return import_dynamic(name, h); }
void on(u32 panel, u32 part, u32 event, u32 function) { call_method(guest_function(ON), part, event, panel, function); }

// ---- The format
constexpr u32 GRAPHICS_TABLE = 0x7586f8, GRAPHICS_DESCRIPTION = 0x444, GRAPHICS_DESCRIBE = 0x6dee40;
void shape_text() {
    const int f = format_chosen();
    write(shape.button, std::string(say("Formato: ", "Aspect ratio: ")) + (f ? formats[f].name : say("schermo", "screen")));
}
void shape_help() {
    write_text(shape.panel + GRAPHICS_DESCRIPTION, say("Il formato dell'immagine: quello dello schermo, 16:9, 16:10 o 21:9. In Risoluzione video ci sono le risoluzioni del formato scelto.\n\nSe non è quello dello schermo, restano delle bande nere.\n\nIl nuovo formato vale dal prossimo avvio del gioco.",
                                                     "The shape of the picture: the one of the screen, 16:9, 16:10 or 21:9. Screen Resolution shows the resolutions of the chosen one.\n\nIf it is not the one of the screen, black bars fill the rest.\n\nA new shape is used from the next start of the game."));
    call_method(guest_function(GRAPHICS_DESCRIBE), shape.panel, ~0u);
}
void shape_hover(Guest &g) { if (shape.panel) shape_help(); done(g); }
void shape_press(Guest &g) {
    if (shape.panel && *at<u32>(shape.button + DOWN)) {
        format_choose((format_chosen() + 1) % 4);
        call_method(guest_function(SOUND), *at<u32>(shape.panel + 0x18), 1u);
        shape_text(); shape_help();
    }
    done(g);
}
void shape_end(Guest &g) {
    if (shape.panel == g.ecx) {
        const u32 panel = g.ecx, table = shape.table;
        method(shape.button, 0, 1u);
        *at<u32>(panel) = GRAPHICS_TABLE;
        guest_free(table);
        shape = {};
        g.ecx = panel;
    }
    g.eip = *at<u32>(GRAPHICS_TABLE);
}

// ---- Making it
constexpr Extent SHAPE{60, 189, 240, 22};              // under the resolution
constexpr int FIRST = 90, STEP = 40, CLOSE = 25, ROWS = 6;
u32 make_part(u32 panel, const char *like, u32 size, u32 make, const Extent &e) {
    const u32 p = u32(call(guest_function(NEW), size));
    std::memset(at(p), 0, size);
    call_method(guest_function(make), p);
    if (make == MAKE_BOX) *at<u32>(p) = BOX_TABLE;
    place = &e;
    { Words name(like); call_method(guest_function(LOAD), panel, p, name.at_, 0u); }
    place = nullptr;
    *at<u32>(p + 0x50) = *at<u32>(panel + 0x24);            // its own number, the next one
    call_method(guest_function(LIST_ADD), panel + 0x20, p);
    return p;
}
u32 own_end(u32 panel, u32 original, u32 end) {             // the functions of this panel, with our own end
    const u32 table = guest_alloc(0x100);
    std::memcpy(at(table), at(original), 0x100);
    *at<u32>(table) = end;
    return *at<u32>(panel) = table;
}
void add_shape(u32 panel) {
    shape.panel = panel;
    shape.button = make_part(panel, "BTN_RESOLUTION", BUTTON_SIZE, MAKE_BUTTON, SHAPE);
    shape.table = own_end(panel, GRAPHICS_TABLE, address("shape_end", shape_end));
    on(panel, shape.button, HOVER, address("shape_hover", shape_hover)); on(panel, shape.button, PRESS, address("shape_press", shape_press));
    shape_text();
}
void add_rows(u32 panel) {
    rows = {}; rows.panel = panel; rows.before = ray_settings(); rows.shade_before = shade_settings();
    int row = ROWS;
    for (int i = 0; i < PARTS; i++) {
        const int top = FIRST + row * CLOSE;
        auto make = [&](const char *like, u32 size, u32 maker, const Extent &e) { rows.part[i] = make_part(panel, like, size, maker, e); };
        if (i >= SHADOWS) { make("CB_FRAMEBUFF", BOX_SIZE, MAKE_BOX, {60, top, 240, CLOSE}); row++; continue; }
        switch (i % 3) {
        case 0: make("BTN_TEXQUAL", BUTTON_SIZE, MAKE_BUTTON, {80, top, 200, CLOSE}); break;
        case 1: make("BTN_TEXQUALLEFT", BUTTON_SIZE, MAKE_BUTTON, {60, top, 24, CLOSE}); break;
        default: make("BTN_TEXQUALRIGHT", BUTTON_SIZE, MAKE_BUTTON, {276, top, 24, CLOSE}); row++;
        }
    }
    rows.table = own_end(panel, PANEL_TABLE, address("menu_end", panel_end));
}
// Closes the file of a panel, when all its parts have been made
void panel_loaded(Guest &g) {
    const u32 panel = g.ecx;
    if (*at<u32>(panel + FLAGS) & 2) {
        if (*at<u32>(panel) == PANEL_TABLE && !rows.panel) add_rows(panel);
        if (*at<u32>(panel) == GRAPHICS_TABLE && !shape.panel) add_shape(panel);
        const u32 file = *at<u32>(panel + 0x2c);
        if (*at<u32>(panel) == HUD_TABLE) hud_loaded(panel);
        else if (const u32 key = file ? *at<u32>(file + 0x14) : 0) { char name[17] = {}; std::memcpy(name, at(key), 16); menus_loaded(panel, name); }
        if (*at<u32>(panel) == 0x756dc8 || *at<u32>(panel) == 0x755c60) hud_message(panel, *at<u32>(panel) == 0x756dc8);
        call_method(guest_function(0x409b80), file);
        if (file) method(file, 0, 1u);
        *at<u32>(panel + 0x2c) = 0; *at<u32>(panel + FLAGS) &= ~2u;
        g.ecx = panel;
        go_on(g, 0x40a890);
        return;
    }
    g.eip = *at<u32>(g.esp); g.esp += 4;
}
// The button that opens the advanced options was pressed
void open_panel(Guest &g) {
    const u32 self = g.ecx;
    if (*at<u32>(at<u32>(g.esp)[1] + DOWN)) {
        const u32 panel = u32(call(guest_function(NEW), PANEL_SIZE)), manager = *at<u32>(self + 0x18);
        call_method(guest_function(MAKE_PANEL), panel, manager, self);
        if (rows.panel == panel) {
            write(rows.part[SHADOWS], say("Ombre RT", "RT shadows")); write(rows.part[MIRRORS], say("Riflessi RT", "RT reflections")); write(rows.part[LIGHT], say("Luce indiretta RT", "RT indirect light"));
            for (int i = 0; i < PARTS; i++) { on(rows.panel, rows.part[i], HOVER, address("menu_hover", hover)); on(rows.panel, rows.part[i], PRESS, address("menu_press", press)); }
            on(panel, panel + DEFAULT_BUTTON, PRESS, address("menu_defaults", defaults)); on(panel, panel + CANCEL_BUTTON, PRESS, address("menu_cancel", cancel));
            refresh();
        }
        call_method(guest_function(SHOW_PANEL), manager, panel, 3u, 1u);
    }
    done(g);
}
const Replacement list[] = { {0x40b8f0, "menu_loaded", panel_loaded}, {0x6e2cf0, "menu_open", open_panel} };
Replacements replacements(list, std::size(list));
}

void menu_extent(const char *panel, Extent &e) {
    if (!strncasecmp(panel, "optgraphics", 16)) {
        if (place) e = *place;
        else if (e.top >= 180 && e.top < 300 && e.left + e.width <= 310) e.top += 30;     // shadows and grass make room for the format
        return;
    }
    if (strncasecmp(panel, "optgraphicsadv", 16)) return;
    if (place) { e = *place; return; }
    // The rows of the original move closer to each other
    if (e.top < FIRST || e.top >= FIRST + ROWS * STEP || e.left + e.width > 310) return;
    const int row = (e.top - FIRST) / STEP;
    if (e.height > CLOSE) e.height = CLOSE;
    e.top = FIRST + row * CLOSE + (CLOSE - e.height) / 2;
}
