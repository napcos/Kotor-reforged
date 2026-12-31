// The menus. A panel of the game is a file with its controls: their places, pictures, letters and colours; what they do is in the
// program, which finds them by name. At the start we read those files, give the controls other places and pictures, and
// write them to a folder that the game sees as its "override". Nothing of the game is kept in our program, and the
// panels that a player has in "override" win over ours.
// The frames behind groups of controls are more labels, added to the files; we make them when a panel is loaded.
#include "menus.hpp"
#include "title.hpp"
#include "talk.hpp"
#include "display.hpp"
#include "gff.hpp"
#include "launcher.hpp"
#include "menu.hpp"
#include "settings.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>

bool menus_on() { static const bool on = setting(OUR_SETTINGS, "KOTOR Reforged", "Menus", 1) != 0; return on; }
MenuSpace menu_space() {
    const Display &d = display();
    const float zoom = std::max(std::min(float(d.game_height) / 600, float(d.game_width) / 800), 1.f);
    const int height = std::min(int(float(d.game_height) / zoom), 600);
    return {int(float(d.game_width) / zoom), height, float(d.height) / float(d.game_height) * zoom};
}

static std::set<std::pair<int, int>> button_sizes;
const std::set<std::pair<int, int>> &menu_buttons() { return button_sizes; }
std::string menu_button(int width, int height, bool lit) { return "rfm_b" + std::to_string(width) + "x" + std::to_string(height) + (lit ? "h" : ""); }

namespace {
using gff::Struct;
struct Box { int x, y, w, h; Box in(int by) const { return {x + by, y + by, w - 2 * by, h - 2 * by}; } };
enum { LABEL = 4, ROW = 5, BUTTON = 6, CHECK = 7, SLIDER = 8, SCROLL = 9, PROGRESS = 10, LIST = 11 };
enum Align { TOP_LEFT = 9, TOP_MIDDLE = 10, TOP_RIGHT = 12, LEFT = 17, MIDDLE = 18, RIGHT = 20 };
const char *const TEXT = "rfm_text", *const TITLE = "rfm_title", *const SMALL = "rfm_small";
struct Tint { float r, g, b; };
constexpr Tint WHITE{0.90f, 0.95f, 1.0f}, SOFT{0.62f, 0.74f, 0.86f}, BLUE{0.25f, 0.68f, 1.0f};
constexpr int GAP = 14, TOP = 108, TALL = 402, BAR = 521, BAR_TALL = 32;

void set_extent(Struct &c, Box b) { if (Struct *e = c.part("EXTENT")) { e->number("LEFT", b.x); e->number("TOP", b.y); e->number("WIDTH", b.w); e->number("HEIGHT", b.h); } }
Struct &border(Struct &c, const char *which) {
    gff::Field &f = c.get(which, 14);
    if (f.list.empty()) f.list.emplace_back();
    Struct &b = f.list[0];
    if (b.fields.empty()) { b.resource("CORNER", ""); b.resource("EDGE", ""); b.resource("FILL", ""); b.number("FILLSTYLE", 2); b.number("DIMENSION", 0); b.number("INNEROFFSET", 0); b.color("COLOR", 1, 1, 1); gff::Field &p = b.get("PULSING", 0); p.data.assign(4, 0); }
    return b;
}
void frame_look(Struct &b, const std::string &kind, int round = 8) {     // the pictures rfm_<kind>c, e and f
    b.resource("CORNER", "rfm_" + kind + "c"); b.resource("EDGE", "rfm_" + kind + "e"); b.resource("FILL", "rfm_" + kind + "f");
    b.number("FILLSTYLE", 2); b.number("DIMENSION", round); b.number("INNEROFFSET", round); b.color("COLOR", 1, 1, 1);
}
void picture_look(Struct &b, const char *name) { b.resource("CORNER", ""); b.resource("EDGE", ""); b.resource("FILL", name); b.number("FILLSTYLE", 2); b.number("DIMENSION", 0); b.number("INNEROFFSET", 0); b.color("COLOR", 1, 1, 1); }

// A line of a list, with the frame that the game gives the colour of what is in it
void row_look(Struct &row) {
    for (const char *which : {"BORDER", "HILIGHT"}) if (Struct *b = row.part(which); b && b->text("CORNER").rfind("invent", 0) == 0) {
        const bool lit = *which == 'H';
        b->resource("CORNER", lit ? "rfm_lc" : "rfm_rc"); b->resource("EDGE", lit ? "rfm_le" : "rfm_re"); b->resource("FILL", lit ? "rfm_lit" : "rfm_row"); b->number("DIMENSION", 6); b->number("INNEROFFSET", 2);
    }
}
struct Panel {
    Struct &top; const MenuSpace space = menu_space();
    int wide = std::min(space.width - 64, 980), left = (space.width - wide) / 2, frames = 0;
    explicit Panel(Struct &t, bool whole = true) : top(t) { if (!whole) return; set_extent(top, {0, 0, space.width, space.height}); picture_look(border(top, "BORDER"), ""); top.color("COLOR", -1, -1, -1); }       // no colour: what is behind stays
    Struct *find(const char *tag) { if (gff::Field *f = top.find("CONTROLS")) for (Struct &c : f->list) if (c.text("TAG") == tag) return &c; return nullptr; }
    Struct *place(const char *tag, Box b) { Struct *c = find(tag); if (c) set_extent(*c, b); return c; }
    void words(const char *tag, Box b, const char *font, int align, Tint t = WHITE) { if (Struct *c = place(tag, b)) words(*c, font, align, t); }
    static void words(Struct &c, const char *font, int align, Tint t) { if (Struct *x = c.part("TEXT")) { x->resource("FONT", font); x->number("ALIGNMENT", align); x->color("COLOR", t.r, t.g, t.b); } }
    void hide(const char *tag) { if (Struct *c = place(tag, {-400, -400, 8, 8})) picture_look(border(*c, "BORDER"), ""); }
    void picture(const char *tag, Box b, const char *name) { if (Struct *c = place(tag, b)) picture_look(border(*c, "BORDER"), name); }
    void button(const char *tag, Box b, const char *font = TEXT) {
        Struct *c = place(tag, b);
        if (!c) return;
        button_sizes.insert({b.w, b.h});
        picture_look(border(*c, "BORDER"), menu_button(b.w, b.h, false).c_str()); picture_look(border(*c, "HILIGHT"), menu_button(b.w, b.h, true).c_str());
        words(*c, font, MIDDLE, WHITE);
    }
    void icon(const char *tag, Box b, const char *name, const char *lit) { if (Struct *c = place(tag, b)) { picture_look(border(*c, "BORDER"), name); picture_look(border(*c, "HILIGHT"), lit); } }
    // A list with its bar on the right. row: how high a line of it is, 0 as it was
    Struct *list(const char *tag, Box b, int row = 0, const char *font = nullptr, int align = 0) {
        Struct *c = place(tag, b);
        if (!c) return nullptr;
        picture_look(border(*c, "BORDER"), ""); border(*c, "BORDER").number("DIMENSION", 4);        // room at the sides
        c->get("LEFTSCROLLBAR", 0).data.assign(4, 0);
        if (Struct *s = c->part("SCROLLBAR")) set_extent(*s, {b.x + b.w - 12, b.y, 12, b.h});
        if (Struct *p = c->part("PROTOITEM")) {
            const int high = row ? row : p->part("EXTENT") ? p->part("EXTENT")->number("HEIGHT") : 40;
            set_extent(*p, {b.x, b.y, b.w - 30, high});
            if (font) words(*p, font, align, WHITE);
            row_look(*p);
        }
        return c;
    }
    void frame(Box b, const char *kind = "p", bool picture = false) {         // behind the controls
        gff::Field *f = top.find("CONTROLS");
        if (!f) return;
        Struct c; c.number("CONTROLTYPE", LABEL); c.get("CONTROLTYPE", 5); c.text("TAG", "RF_" + std::to_string(frames++)); c.number("ID", 900 + frames); c.text("Obj_Parent", top.text("TAG"));
        gff::Field e; e.name = "EXTENT"; e.type = 14; e.list.emplace_back(); c.fields.push_back(e);
        set_extent(c, b);
        if (picture) picture_look(border(c, "BORDER"), kind); else frame_look(border(c, "BORDER"), kind);
        f->list.push_back(c);
    }
    void title(const char *tag) { words(tag, {left + 4, 70, wide - 8, 32}, TITLE, LEFT); }
    // The game puts the picture of the map as in a menu of 640x480 in the middle of the screen
    Box old_place(Box b) const { return {b.x - (space.width - 640) / 2, b.y - (space.height - 480) / 2, b.w, b.h}; }
    void people() {             // who the menu is about, at the bottom on the left
        const int y = BAR;
        icon("BTN_CHARLEFT", {left, y, 32, 32}, "rfm_prev", "rfm_prevh"); icon("BTN_CHARRIGHT", {left + 36 * 3, y, 32, 32}, "rfm_prev", "rfm_prevh");
        for (int i = 0; i < 2; i++) place(i ? "BTN_CHANGE2" : "BTN_CHANGE1", {left + 36 * (i + 1), y, 32, 32});
    }
    Box action(int from_right, int w = 170) const { return {left + wide - (w + GAP) * (from_right + 1) + GAP, BAR, w, BAR_TALL}; }
};

// ---- Each menu
void tabs(Panel &p) {
    static const struct { const char *label, *button, *name; } all[] = {{"LBLH_EQU", "BTN_EQU", "equ"}, {"LBLH_INV", "BTN_INV", "inv"}, {"LBLH_CHA", "BTN_CHAR", "cha"}, {"LBLH_ABI", "BTN_ABI", "abi"}, {"LBLH_MSG", "BTN_MSG", "msg"}, {"LBLH_JOU", "BTN_JOU", "jou"}, {"LBLH_MAP", "BTN_MAP", "map"}, {"LBLH_OPT", "BTN_OPT", "opt"}};
    set_extent(p.top, {0, 0, p.space.width, 66});
    const int w = 64, x = (p.space.width - 8 * w) / 2;
    p.frame({x - 8, 12, 8 * w + 16, 50}, "p");
    for (int i = 0; i < 8; i++) {
        const Box b{x + w * i + 2, 17, w - 4, 40};
        p.icon(all[i].label, b, (std::string("rfm_") + all[i].name).c_str(), (std::string("rfm_") + all[i].name + "h").c_str());
        p.place(all[i].button, b);
    }
}
void inventory(Panel &p) {
    const int w = (p.wide - GAP) / 2, x = p.left + w + GAP, rest = p.wide - w - GAP;
    p.title("LBL_INV");
    p.frame({p.left, TOP, w, TALL}); p.list("LB_ITEMS", Box{p.left, TOP, w, TALL}.in(8), 0, TEXT, MIDDLE);
    p.frame({x, TOP, rest, 124});
    p.frame({x + 10, TOP + 10, 104, 104}, "q"); p.hide("LBL_BGPORT"); p.place("LBL_PORT", {x + 12, TOP + 12, 100, 100});
    p.picture("LBL_BGSTATS", {x + 126, TOP + 10, 48, 104}, "rfm_stats");
    p.words("LBL_VIT", {x + 180, TOP + 12, 84, 48}, TEXT, LEFT); p.words("LBL_DEF", {x + 180, TOP + 64, 84, 48}, TEXT, LEFT);
    p.words("LBL_CREDITS", {x + rest - 124, TOP + 16, 110, 24}, TEXT, RIGHT, SOFT); p.words("LBL_CREDITS_VALUE", {x + rest - 124, TOP + 42, 110, 28}, TITLE, RIGHT);
    const int y = TOP + 124 + GAP, high = TALL - 124 - GAP - BAR_TALL - 10;
    p.frame({x, y, rest, high}); p.list("LB_DESCRIPTION", Box{x, y, rest, high}.in(12), 0, TEXT, TOP_LEFT);
    p.button("BTN_QUESTITEMS", {x, TOP + TALL - BAR_TALL, rest, BAR_TALL});
    p.people(); p.button("BTN_USEITEM", p.action(1)); p.button("BTN_EXIT", p.action(0));
}
void equipment(Panel &p) {
    const int w = p.wide * 52 / 100, x = p.left + w + GAP, rest = p.wide - w - GAP, slot = 66, step = 72;
    p.words("LBL_TITLE", {p.left + 4, 70, w - 8, 32}, TITLE, LEFT); p.words("LBL_SELECTTITLE", {x + 4, 70, rest - 8, 32}, TEXT, LEFT, SOFT);
    p.frame({p.left, TOP, w, TALL});
    const int sx = p.left + w - 16 - 2 * step - slot, sy = TOP + 44, px = p.left + 16;
    // While an object is chosen the game hides the person and the slots, and shows what the object is in their place
    const int face = p.left + (sx - p.left - 128) / 2;
    if (Struct *c = p.place("LBL_PORT_BORD", {face - 2, sy + 39, 132, 132})) frame_look(border(*c, "BORDER"), "q");
    p.place("LBL_PORTRAIT", {face, sy + 41, 128, 128});
    p.hide("LBL_TXTBAR"); p.words("LBL_SLOTNAME", {sx, TOP + 12, 2 * step + slot, 24}, TEXT, MIDDLE, SOFT);
    static const char *const slots[3][3] = {{"IMPLANT", "HEAD", "HANDS"}, {"ARM_L", "BODY", "ARM_R"}, {"WEAP_L", "BELT", "WEAP_R"}};
    for (int i = 0; i < 9; i++) {
        const Box b{sx + step * (i % 3), sy + step * (i / 3), slot, slot};
        p.icon((std::string("BTN_INV_") + slots[i / 3][i % 3]).c_str(), b, "rfm_slot", "rfm_sloth");
        p.place((std::string("LBL_INV_") + slots[i / 3][i % 3]).c_str(), b.in(1));
    }
    const int y = TOP + TALL - 118, bx = px + 134, bw = w - 32 - 134, col = bw / 4;
    p.picture("LBL_DEF_INFO", {px, y, 48, 104}, "rfm_stats");
    p.words("LBL_VITALITY", {px + 54, y + 2, 72, 48}, TEXT, LEFT); p.words("LBL_DEF", {px + 54, y + 54, 72, 48}, TEXT, LEFT);
    p.hide("LBL_ATTACK_INFO"); p.frame({bx, y, bw, 104}, "q");
    for (int row = 0; row < 2; row++) {
        const int top = y + 14 + 40 * row;
        p.words(row ? "LBL_TOHITL" : "LBL_ATKL", {bx, top, col, 36}, TEXT, MIDDLE); p.words(row ? "LBL_TOHIT" : "LBL_DAMAGE", {bx + col, top, bw - 2 * col, 36}, TEXT, MIDDLE, SOFT); p.words(row ? "LBL_TOHITR" : "LBL_ATKR", {bx + bw - col, top, col, 36}, TEXT, MIDDLE);
    }
    p.list("LB_DESC", {p.left + 14, TOP + 14, w - 28, TALL - 118 - 28}, 0, TEXT, TOP_LEFT); p.words("LBL_CANTEQUIP", {bx + 8, y + 8, bw - 16, 88}, TEXT, MIDDLE, {1, 0.42f, 0.36f});
    p.frame({x, TOP, rest, TALL}); p.list("LB_ITEMS", Box{x, TOP, rest, TALL}.in(8), 0, TEXT, MIDDLE);
    p.people(); p.button("BTN_EQUIP", p.action(1)); p.button("BTN_BACK", p.action(0));
}
void character(Panel &p) {
    const int w = p.wide * 42 / 100, x = p.left + w + GAP, rest = p.wide - w - GAP;
    p.title("LBL_NAME");
    p.frame({p.left, TOP, w, TALL}, "q");
    for (const char *l : {"LBL_3DCHAR", "BTN_3DCHAR"}) p.place(l, Box{p.left, TOP, w, TALL}.in(3));
    for (const char *l : {"LBL_ADORN", "LBL_BEVEL", "LBL_BEVEL2"}) p.hide(l);
    p.icon("SLD_ALIGN", {p.left + 12, TOP + 48, 68, TALL - 96}, "rfm_align", "rfm_align");
    p.words("LBL_LIGHT", {p.left + 16, TOP + 16, 160, 24}, TEXT, LEFT); p.words("LBL_DARK", {p.left + 16, TOP + TALL - 40, 160, 24}, TEXT, LEFT);
    for (int i = 0; i < 10; i++) p.place(("LBL_GOOD" + std::to_string(i + 1)).c_str(), {p.left + w - 38, TOP + 14 + 28 * i, 24, 24});
    p.place("LBL_MORE", {p.left + w - 38, TOP + 14 + 280, 25, 14});
    p.button("BTN_AUTO", {p.left + w / 2 - 80, TOP + TALL - 104, 160, 40}); p.button("BTN_LEVELUP", {p.left + w / 2 - 80, TOP + TALL - 58, 160, 40});
    // Class and level
    p.frame({x, TOP, rest, 88});
    const int a = x + 16, right = x + rest - 16;
    p.words("LBL_CLASS", {a, TOP + 8, 200, 24}, TEXT, LEFT, SOFT); p.words("LBL_LEVEL", {right - 120, TOP + 8, 120, 24}, TEXT, RIGHT, SOFT);
    for (int i = 0; i < 2; i++) { const std::string n = std::to_string(i + 1); p.words(("LBL_CLASS" + n).c_str(), {a, TOP + 33 + 25 * i, rest - 100, 24}, TEXT, LEFT); p.words(("LBL_LEVEL" + n).c_str(), {right - 60, TOP + 33 + 25 * i, 60, 24}, TEXT, RIGHT); }
    // Attributes, and next to them what comes from them
    const int half = (rest - GAP) / 2, y = TOP + 88 + GAP, high = 6 * 33 + 16, b = x + half + GAP;
    p.frame({x, y, half, high}); p.frame({b, y, rest - half - GAP, high});
    static const char *const names[6][3] = {{"LBL_STRENGTH", "LBL_STR", "LBL_STR_MOD"}, {"LBL_DEXTERITY", "LBL_DEX", "LBL_DEX_MOD"}, {"LBL_CONSTITUTION", "LBL_CON", "LBL_CON_MOD"}, {"LBL_INTELLIGENCE", "LBL_INT", "LBL_INT_MOD"}, {"LBL_WISDOM", "LBL_WIS", "LBL_WIS_MOD"}, {"LBL_CHARISMA", "LBL_CHA", "LBL_CHA_MOD"}};
    static const char *const others[6][2] = {{"LBL_VITALITY", "LBL_VITALITY_STAT"}, {"LBL_FORCE", "LBL_FORCE_STAT"}, {"LBL_DEFENSE", "LBL_DEFENSE_STAT"}, {"LBL_FORTITUDE", "LBL_FORTITUDE_STAT"}, {"LBL_REFLEX", "LBL_REFLEX_STAT"}, {"LBL_WILL", "LBL_WILL_STAT"}};
    for (int i = 0; i < 6; i++) {
        const int top = y + 8 + 33 * i, end = x + half - 12, last = b + rest - half - GAP - 12;
        p.words(names[i][0], {a, top, half - 100, 33}, TEXT, LEFT, SOFT); p.words(names[i][1], {end - 74, top, 36, 33}, TEXT, RIGHT); p.words(names[i][2], {end - 34, top, 34, 33}, TEXT, RIGHT, BLUE);
        p.words(others[i][0], {b + 14, top, rest - half - GAP - 74, 33}, TEXT, LEFT, SOFT); p.words(others[i][1], {last - 84, top, 84, 33}, TEXT, RIGHT);
    }
    const int bottom = y + high + GAP, tall = TOP + TALL - bottom, middle = x + rest / 2;
    p.frame({x, bottom, rest, tall});
    p.words("LBL_EXPERIENCE", {a, bottom + tall / 2 - 26, rest / 2 - 24, 24}, TEXT, MIDDLE, SOFT); p.words("LBL_EXPERIENCE_STAT", {a, bottom + tall / 2, rest / 2 - 24, 28}, TITLE, MIDDLE);
    p.words("LBL_NEXT_LEVEL", {middle + 8, bottom + tall / 2 - 26, rest / 2 - 24, 24}, TEXT, MIDDLE, SOFT); p.words("LBL_NEEDED_XP", {middle + 8, bottom + tall / 2, rest / 2 - 24, 28}, TITLE, MIDDLE);
    p.people(); p.button("BTN_SCRIPTS", p.action(1)); p.button("BTN_EXIT", p.action(0));
}
void abilities(Panel &p) {
    const int w = (p.wide - GAP) / 2, x = p.left + w + GAP, rest = p.wide - w - GAP, third = (p.wide - 2 * 8) / 3;
    p.button("BTN_SKILLS", {p.left, 72, third, 30}); p.button("BTN_POWERS", {p.left + third + 8, 72, third, 30}); p.button("BTN_FEATS", {p.left + 2 * third + 16, 72, third, 30});
    p.frame({p.left, TOP, w, 124}); p.frame({p.left + 10, TOP + 10, 104, 104}, "q"); p.place("LBL_PORTRAIT", {p.left + 12, TOP + 12, 100, 100}); p.hide("LBL_INFOBG");
    static const char *const rows[3][2] = {{"LBL_SKILLRANK", "LBL_RANKVAL"}, {"LBL_BONUS", "LBL_BONUSVAL"}, {"LBL_TOTAL", "LBL_TOTALVAL"}};
    for (int i = 0; i < 3; i++) { p.words(rows[i][0], {p.left + 128, TOP + 11 + 34 * i, w - 200, 34}, TEXT, LEFT, SOFT); p.words(rows[i][1], {p.left + w - 66, TOP + 11 + 34 * i, 50, 34}, TEXT, RIGHT); }
    const int y = TOP + 124 + GAP, high = TALL - 124 - GAP;
    p.frame({p.left, y, w, high}); p.list("LB_ABILITY", Box{p.left, y, w, high}.in(8), 0, TEXT, MIDDLE);
    p.frame({x, TOP, rest, TALL}); p.words("LBL_NAME", {x + 14, TOP + 10, rest - 28, 34}, TITLE, LEFT); p.list("LB_DESC", {x + 14, TOP + 52, rest - 24, TALL - 64}, 0, TEXT, TOP_LEFT);
    p.people(); p.button("BTN_EXIT", p.action(0));
}
void messages(Panel &p) {
    p.title("LBL_MESSAGES");
    p.frame({p.left, TOP, p.wide, TALL});
    p.list("LB_MESSAGES", Box{p.left, TOP, p.wide, TALL}.in(12), 0, TEXT, TOP_LEFT); p.list("LB_DIALOG", Box{p.left, TOP, p.wide, TALL}.in(12), 0, TEXT, TOP_LEFT);
    p.button("BTN_SHOW", {p.left, BAR, 280, BAR_TALL}); p.button("BTN_EXIT", p.action(0));
}
void journal(Panel &p) {
    const int w = p.wide * 42 / 100, x = p.left + w + GAP, rest = p.wide - w - GAP, high = TALL - BAR_TALL - 10;
    p.title("LBL_TITLE");
    p.frame({p.left, TOP, w, high}); p.list("LB_ITEMS", Box{p.left, TOP, w, high}.in(8), 0, TEXT, MIDDLE);
    p.frame({x, TOP, rest, high}); p.list("LBL_ITEM_DESCRIPTION", Box{x, TOP, rest, high}.in(12), 0, TEXT, TOP_LEFT);
    p.button("BTN_QUESTITEMS", {p.left, TOP + TALL - BAR_TALL, w, BAR_TALL}); p.button("BTN_SWAPTEXT", {x, TOP + TALL - BAR_TALL, rest, BAR_TALL});
    p.button("BTN_SORT", {p.left, BAR, w, BAR_TALL}); p.button("BTN_EXIT", p.action(0));
}
void map(Panel &p) {
    const int high = TALL - 48, middle = p.left + p.wide / 2;
    p.title("LBL_Area");
    p.frame({p.left, TOP, p.wide, high}); p.place("LBL_Map", p.old_place({middle - 220, TOP + (high - 256) / 2, 440, 256}));
    p.picture("LBL_COMPASS", {p.left + p.wide - 76, TOP + 12, 64, 64}, "rfm_north");
    const int y = TOP + TALL - 38;
    p.frame({p.left, y, p.wide, 38}); p.words("LBL_MapNote", {p.left + 50, y, p.wide - 100, 38}, TEXT, MIDDLE);
    p.icon("BTN_UP", {p.left + 10, y + 6, 26, 26}, "rfm_up", "rfm_uph"); p.icon("BTN_DOWN", {p.left + p.wide - 36, y + 6, 26, 26}, "rfm_down", "rfm_downh");
    p.button("BTN_PRTYSLCT", {p.left, BAR, 220, BAR_TALL}); p.button("BTN_RETURN", {p.left + 220 + GAP, BAR, 220, BAR_TALL}); p.button("BTN_EXIT", p.action(0));
}
void options_menu(Panel &p) {
    const int w = std::min(p.wide * 45 / 100, 380), x = p.left + w + GAP, rest = p.wide - w - GAP;
    p.title("LBL_TITLE");
    static const char *const all[] = {"BTN_LOADGAME", "BTN_SAVEGAME", "BTN_GAMEPLAY", "BTN_FEEDBACK", "BTN_AUTOPAUSE", "BTN_GRAPHICS", "BTN_SOUND"};
    for (int i = 0; i < 7; i++) p.button(all[i], {p.left, TOP + 48 * i, w, 40});
    p.button("BTN_QUIT", {p.left, TOP + TALL - 40, w, 40});
    p.frame({x, TOP, rest, TALL}); p.list("LB_DESC", Box{x, TOP, rest, TALL}.in(16), 0, TEXT, TOP_LEFT);
    p.button("BTN_EXIT", p.action(0));
}
// A box of glass on the left; what is behind is the scene in title.cpp
void main_menu(Panel &p) {
    const int w = 300, x = std::max(p.space.width / 16, 40), tall = 442, y = (p.space.height - tall) / 2, right = p.space.width - std::max(p.space.width / 24, 24);
    static const char *const all[] = {"BTN_NEWGAME", "BTN_LOADGAME", "BTN_MOVIES", "BTN_OPTIONS", "BTN_EXIT"};
    p.place("LBL_3DVIEW", {0, 0, p.space.width, p.space.height});
    p.frame({x, y, w, tall}, "g");
    p.place("LBL_GAMELOGO", {x + 14, y - 40, 272, 272}); p.hide("LBL_MENUBG");
    for (int i = 0; i < 5; i++) p.button(all[i], {x + 26, y + 178 + 50 * i, w - 52, 40});
    p.button("BTN_WARP", {x + 26, y + tall + 12, w - 52, 32});
    p.place("LBL_LUCAS", {right - 44, p.space.height - 64, 44, 44}); p.place("LBL_BW", {right - 44 - 108, p.space.height - 54, 96, 24});
    p.words("LBL_NEWCONTENT", {x + w + GAP, p.space.height - 64, 300, 44}, SMALL, LEFT, SOFT);
}
// What is said, and the answers. Their places are found while they are shown: see talk.cpp
void dialog(Panel &p) {
    if (Struct *c = p.find("LBL_MESSAGE")) p.words(*c, "fnt_d16x16", TOP_MIDDLE, WHITE);
    if (Struct *c = p.find("LB_REPLIES")) {
        c->get("LEFTSCROLLBAR", 0).data.assign(4, 0);
        if (Struct *s = c->part("SCROLLBAR")) set_extent(*s, {532, 0, 12, 98});
        if (Struct *r = c->part("PROTOITEM")) set_extent(*r, {0, 0, 528, 19});
    }
    p.frame({0, 0, 544, 100}, "p"); p.frame({0, 0, 544, 100}, "s");
}
// Questions and advice. The game makes it higher for its words, and moves the buttons down
void confirm(Panel &p) {
    set_extent(p.top, {150, 200, 340, 110});
    p.place("LB_MESSAGE", {4, 14, 318, 20});      // its words begin further to the right
    if (Struct *c = p.find("LB_MESSAGE")) {
        if (Struct *r = c->part("PROTOITEM")) { set_extent(*r, {2, 16, 304, 16}); Panel::words(*r, "dialogfont16x16", TOP_MIDDLE, WHITE); }
        if (Struct *b = c->part("SCROLLBAR")) set_extent(*b, {324, 14, 12, 20});
    }
    p.button("BTN_OK", {100, 50, 140, 24}, "dialogfont16x16"); p.button("BTN_CANCEL", {100, 78, 140, 24}, "dialogfont16x16");
}
// The place that a door leads to
void area(Panel &p) {
    if (Struct *c = p.place("LBL_TEXTBG", {0, 0, 400, 34})) frame_look(border(*c, "BORDER"), "p");
    p.place("LBL_ICON", {8, 4, 26, 26}); p.words("LBL_DESCRIPTION", {40, 8, 320, 20}, "fnt_d16x16", TOP_MIDDLE);
}
const std::map<std::string, void (*)(Panel &)> own = {{"confirm", confirm}, {"areatransition", area}, {"mainmenu", main_menu}, {"dialog", dialog}, {"top", tabs}, {"inventory", inventory}, {"equip", equipment}, {"character", character}, {"abilities", abilities}, {"messages", messages}, {"journal", journal}, {"map", map}, {"optionsingame", options_menu}};

// All the others keep their places: only the colours of the words change
void recolor(Struct &s) {
    for (gff::Field &f : s.fields) {
        if (f.name == "TEXT" && f.type == 14) {
            float c[3];
            if (f.list[0].color("COLOR", c)) {
                if (c[0] < 0.15f && c[1] > 0.5f && c[1] < 0.75f && c[2] > 0.85f) f.list[0].color("COLOR", WHITE.r, WHITE.g, WHITE.b);
                else if (c[0] > 0.9f && c[1] > 0.9f && c[2] < 0.2f) f.list[0].color("COLOR", BLUE.r, BLUE.g, BLUE.b);
            }
        }
        for (const char *lit : {"HILIGHT", "SELECTED", "HILIGHTSELECTED", "BORDER"}) if (f.name == lit && f.type == 14) {
            float c[3];
            if (f.list[0].color("COLOR", c) && c[0] > 0.9f && c[1] > 0.9f && c[2] < 0.2f) f.list[0].color("COLOR", 1, 1, 1);
        }
        for (Struct &i : f.list) recolor(i);
    }
}
// The other panels as large as a menu keep their places. The picture behind them has frames and lines of the original: ours
// is a plain sheet around the controls, and the buttons and lists that had their frame only in that picture get their own
bool same(const std::string &n, std::initializer_list<const char *> list) { return std::any_of(list.begin(), list.end(), [&](const char *s) { return n == s; }); }
bool special(const std::string &n) { return n.rfind("pazaak", 0) == 0 || same(n, {"computer", "computercamera", "galaxymap", "loadscreen", "startscreen", "splashscreen", "ntscpat", "credits", "fade", "debug"}); }
void plain(Struct &top, const std::string &name) {
    gff::Field *f = top.find("CONTROLS"); Struct *e = top.part("EXTENT");
    if (!f || !e) return;
    Panel p(top, false);
    const bool whole = e->number("WIDTH") == 640 && e->number("HEIGHT") == 480;
    int x0 = 640, y0 = 480, x1 = 0, y1 = 0;
    std::vector<Box> lists;
    for (Struct &c : f->list) {
        const Struct *x = c.part("EXTENT"); Struct *b = c.part("BORDER"), *t = c.part("TEXT");
        if (!x || !b) continue;
        const Box at_{x->number("LEFT"), x->number("TOP"), x->number("WIDTH"), x->number("HEIGHT")};
        const std::string corner = b->text("CORNER"), fill = b->text("FILL"); const int type = c.number("CONTROLTYPE");
        if (at_.w < 600) { x0 = std::min(x0, at_.x); y0 = std::min(y0, at_.y); x1 = std::max(x1, at_.x + at_.w); y1 = std::max(y1, at_.y + at_.h); }
        if (type == BUTTON && t && at_.w > 50 && at_.h > 12 && fill.empty() && (corner.empty() || corner == "boxline1")) p.button(c.text("TAG").c_str(), at_, t->text("FONT").c_str());
        if (type == LIST) {
            Struct *row = c.part("PROTOITEM"), *bar = c.part("SCROLLBAR");
            if (corner.empty() && fill.empty() && at_.w > 60) {         // a frame behind it, and room for the words
                const Struct *on = bar ? bar->part("EXTENT") : nullptr; const int w = on ? on->number("WIDTH") + 2 : 0; const bool before = on && on->number("LEFT") < at_.x + at_.w / 2;
                const Box behind{at_.x + (before ? w : 0), at_.y, at_.w - w, at_.h};
                if (std::none_of(lists.begin(), lists.end(), [&](const Box &o) { return o.x == behind.x && o.y == behind.y; })) lists.push_back(behind);        // of two in the same place only one is seen
                set_extent(c, {at_.x + (before ? 0 : 8), at_.y + 6, at_.w - 8, at_.h - 12});
                if (row && row->part("EXTENT")) { Struct &r = *row->part("EXTENT"); r.number("LEFT", r.number("LEFT") + (before ? 0 : 8)); r.number("WIDTH", r.number("WIDTH") - (before ? 8 : 14)); }
            }
            if (row) row_look(*row);
        }
    }
    if (!whole || x1 <= x0) return;
    picture_look(border(top, "BORDER"), ""); top.color("COLOR", -1, -1, -1);
    p.frame({x0 - 14, y0 - 12, x1 - x0 + 28, y1 - y0 + 24});
    for (const Box &b : lists) p.frame(b, "q");
    if (name == "maincg") p.frame({56, 192, 39, 84}, "rfm_stats", true);
    if (name == "name") p.frame({180, 220, 281, 41}, "q");
}
bool in_play(const std::string &n) { return n.rfind("mipc", 0) == 0 || n.rfind("mi8x6", 0) == 0 || n == "maininterface" || n.rfind("tooltip", 0) == 0; }

bool from_title(const std::string &n) { return n.rfind("opt", 0) == 0 || same(n, {"titlemovie", "saveload"}); }        // opened from the main menu
std::map<std::string, int> frame_counts;                 // of ours in each file
void make_panels(const std::string &folder) {
    int changed = 0;
    for (const auto &[name, bytes] : game_files(2047)) {
        if (in_play(name)) continue;
        Struct top;
        if (!gff::read(bytes, top) || !top.find("CONTROLS")) continue;
        recolor(top);
        if (const auto i = own.find(name.rfind("mainmenu", 0) == 0 ? "mainmenu" : name); i != own.end()) { Panel p(top, !same(name, {"dialog", "confirm", "areatransition"})); i->second(p); }
        else if (!special(name)) plain(top, name);
        for (const Struct &c : top.find("CONTROLS")->list) if (c.text("TAG").rfind("RF_", 0) == 0) frame_counts[name]++;
        const std::string out = gff::write("GUI ", top);
        if (FILE *f = fopen((folder + "/" + name + ".gui").c_str(), "wb")) { fwrite(out.data(), 1, out.size(), f); fclose(f); changed++; }
    }
    note("menus: %d panels changed, %dx%d for the game", changed, menu_space().width, menu_space().height);
}

// Looks for the ends of the lines of a text. A letter of ours is not a whole number of pixels of the game wide, and the
// original rounds each one down: long lines came out wider than their place. So we tell it less room, by as much as it
// is wrong about these letters
constexpr u32 TEXT_TABLE = 0x741878, PLAY_TABLE = 0x753f50;
void text_lines(Guest &g) {
    const u32 t = g.ecx, words = *at<u32>(t + 0x14);
    i32 &width = at<i32>(g.esp)[1];
    if (const int w = width == -1 ? *at<short>(t + 0xc) : width; words && *at<u32>(t + 0xc) && w > 60) {
        const u32 font = *at<u32>(t + 0x18), letters = u32(call_method(at<u32>(*at<u32>(font))[0x38 / 4], font));
        const u32 left = *at<u32>(letters + 0x18), right = *at<u32>(letters + 0x24);
        float real = 0, counted = 0;
        for (const u8 *c = at<u8>(words); *c; c++) {
            if (*c < ' ') continue;
            const float x = ((*at<float>(right + *c * 12) - *at<float>(left + *c * 12)) * *at<float>(letters + 0xc) + *at<float>(letters + 0x10)) * *at<float>(t + 0x40) * 100;
            real += x; counted += std::floor(x);
        }
        if (real > float(w) * 0.9f && counted > 0) width = int(float(w) * counted / real * 0.97f);     // not each line has the same letters
        g.ecx = t;
    }
    g.eip = guest_function(0x45a2f0);
}

// The interface during play is about to be drawn
void play_draw(Guest &g) { play_keep(); g.eip = guest_function(0x68b4a0); }

// ---- The frames
constexpr u32 NEW = 0x6fa7e6, MAKE_LABEL = 0x41acd0, LOAD = 0x40b930, STRING = 0x5e5a90, STRING_END = 0x5e5c20;
std::set<u32> at_left;                                  // panels that stand where the box of the main menu was, when it is behind them
std::map<u32, std::vector<u32>> frames_of;              // by panel. The game does not know that they are ours to delete: done when another panel comes to the same place
}

std::vector<u32> menus_frames(u32 panel) { const auto i = frames_of.find(panel); return i == frames_of.end() ? std::vector<u32>() : i->second; }
std::string menus_folder() {
    if (!menus_on()) return "";
    static const std::string made = [] {
        namespace fs = std::filesystem;
        const std::string folder = user_place() + "menu";
        std::error_code e;
        fs::create_directories(folder, e);
        if (e) { note("no folder %s: the menus of the game are used", folder.c_str()); return std::string(); }
        make_panels(folder);
        menus_draw(folder, menu_space().scale);
        portraits_make(folder);
        // Two colours of the program: of words that are off, and of the ones pointed at
        const float off[3] = {0.36f, 0.44f, 0.53f}, lit[3] = {1, 1, 1};
        *at<u32>(TEXT_TABLE + 0x4c) = import_dynamic("text_lines", text_lines);
        *at<u32>(PLAY_TABLE + 0x34) = import_dynamic("play_draw", play_draw);
        std::memcpy(at(0x78d3b4), off, 12); std::memcpy(at(0x78d3c0), lit, 12);
        return folder;
    }();
    return made;
}

void menus_loaded(u32 panel, const char *name) {
    if (!menus_on() || menus_folder().empty()) return;
    std::string low = name;
    for (char &c : low) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    // Colours of the program, made when it starts: of words and lines, of what is chosen, of an object that nobody wears
    static const struct { u32 place; float c[3]; } colors[] = {{0x7a23b4, {0.45f, 0.78f, 1}}, {0x7a23c0, {1, 1, 1}}, {0x7a23fc, {0.42f, 0.52f, 0.64f}}, {0x7a2408, {0.36f, 0.44f, 0.53f}}};
    for (const auto &i : colors) std::memcpy(at(i.place), i.c, 12);
    if (const auto old = frames_of.find(panel); old != frames_of.end()) {
        // The end of a label frees what is at 18: there we keep the panel, which is not the label's
        for (u32 l : old->second) *at<u32>(l + 0x18) = 0, call_method(at<u32>(*at<u32>(l))[0], l, 1u);
        frames_of.erase(old);
    }
    if (low.rfind("mainmenu", 0) == 0) play_forget();
    if (from_title(low)) at_left.insert(panel); else at_left.erase(panel);
    const auto count = frame_counts.find(low);
    if (count == frame_counts.end()) return;
    std::vector<u32> made;
    for (int i = 0; i < count->second; i++) {
        const u32 p = u32(call(guest_function(NEW), 0x140u));
        std::memset(at(p), 0, 0x140);
        call_method(guest_function(MAKE_LABEL), p);
        char tag[16]; std::snprintf(tag, sizeof tag, "RF_%d", i);
        const u32 letters = guest_alloc(16), string = guest_alloc(16);
        std::memcpy(at(letters), tag, sizeof tag);
        call_method(guest_function(STRING), string, letters);
        call_method(guest_function(LOAD), panel, p, string, 0u);
        call_method(guest_function(STRING_END), string);
        guest_free(string); guest_free(letters);
        *at<u32>(p + 0x18) = panel;
        made.push_back(p);
    }
    frames_of[panel] = made;
}

namespace {
void go_back(Guest &g, u32 words) { g.eip = *at<u32>(g.esp); g.esp += 4 + 4 * words; }
constexpr u32 TABS = 0x750148, MAIN_MENU = 0x752f70;
u32 main_menu_of(u32 screen) {          // while it is open, also under another panel
    for (i32 i = 0; i < *at<i32>(screen + 0x8c); i++) if (const u32 p = at<u32>(*at<u32>(screen + 0x88))[i]; p && *at<u32>(p) == MAIN_MENU) return p;
    return 0;
}
u32 first_of(u32 screen) {              // the panel drawn first
    for (i32 i = 0; i < *at<i32>(screen + 0x8c); i++) if (const u32 p = at<u32>(*at<u32>(screen + 0x88))[i]; p && *at<u32>(p + 0x44) & 4) return p;
    return 0;
}
// Where a panel is on the screen: as its file says, in the middle, or as in a menu of 640x480 in the middle. Our tabs: in a menu of ours
void panel_place(Guest &g) {
    const u32 p = g.ecx;
    u32 &flags = *at<u32>(p + 0x44);
    Extent &e = *at<Extent>(at<u32>(g.esp)[1]);
    e = *at<Extent>(p + 4);
    const i32 w = *at<short>(*at<u32>(p + 0x18) + 0x6c), h = *at<short>(*at<u32>(p + 0x18) + 0x6e);
    // Where the pointer is, the original compares with a menu of 640x480, or with this place when the panel says so
    if (menus_on() && e.width == menu_space().width && e.width != 640) flags |= 1;
    if (flags & 8) { e.left += (w - e.width) / 2; e.top += (h - e.height) / 2; }
    else if (*at<u32>(p) == TABS && menus_on() && !menus_folder().empty()) {
        e.left += (w - menu_space().width) / 2; e.top += (h - menu_space().height) / 2;
    } else {
        if (flags & 0x20) e.left += (w - 640) / 2;
        if (flags & 0x40) e.top += (h - 480) / 2;
    }
    if (at_left.count(p) && e.width < w && main_menu_of(*at<u32>(p + 0x18))) {
        const auto f = frames_of.find(p);
        const i32 inside = f == frames_of.end() || f->second.empty() ? 0 : at<Extent>(f->second[0] + 4)->left, room = menu_space().width;
        flags |= 1; e.left = std::min(e.left, (w - room) / 2 + room / 16 - inside);
    }     // so that Malak is seen
    go_back(g, 1);
}
// Draws a panel: what is behind, our frames, and its controls
void panel_draw(Guest &g) {
    const u32 p = g.ecx, how = at<u32>(g.esp)[1];
    if (menus_on()) {           // a menu is over a dark sheet: put the game there, as it was seen last
        const bool sheet = *at<u8>(*at<u32>(p + 0x18) + 0x70) > 0;
        if (sheet && p == first_of(*at<u32>(p + 0x18)) && !main_menu_of(*at<u32>(p + 0x18))) play_show();
    }
    const bool talk = menus_on() && is_talk(p);
    int only = 1000;                    // of our frames
    if (talk && !talk_draw(p, only)) { go_back(g, 1); return; }
    const Extent &e = *at<Extent>(p + 4);
    const u32 screen = *at<u32>(p + 0x18);
    const bool title = menus_on() && *at<u32>(p) == MAIN_MENU, under = title && !(*at<u32>(p + 0x44) & 0x80);      // under another panel: only its scene is drawn
    if (title) title_frame();
    if ((*at<u32>(p + 0x44) & 0x80 || under) && e.left >= 0 && e.top >= 0 && e.height > 0 && e.width > 0 && e.left + e.width <= *at<short>(screen + 0x6c) && e.top + e.height <= *at<short>(screen + 0x6e)) {
        const u32 count = *at<u32>(p + 0x24);
        const u32 room = guest_alloc(16);
        call_method(guest_function(0x40aa00), p, room);
        const Extent on = *at<Extent>(room);
        guest_free(room);
        call(guest_function(0x4591b0));
        if (u32(call(guest_function(0x4592f0), on.left, on.top, on.width, on.height, p + 0x50, 0u, *at<u32>(p + 0x4c)))) {
            auto draw = [&](u32 c) { call_method(at<u32>(*at<u32>(c))[0x38 / 4], c, how); };
            const u32 back = *at<u32>(p + 0x5c);
            call_method(at<u32>(*at<u32>(back))[0xc / 4], back, how);
            const u32 scene = title ? p + 0x360 : 0;         // behind our frames
            if (scene) draw(scene);
            if (const auto f = frames_of.find(p); !under && f != frames_of.end()) for (u32 c : f->second) if (only-- > 0) draw(c);
            for (i32 i = 0; !under && i < i32(count); i++) { const u32 c = at<u32>(*at<u32>(p + 0x20))[i]; if (c && c != scene && *at<u32>(c + 0x44) & 2) draw(c); }
            call(guest_function(0x459580));
        }
        call(guest_function(0x4592b0));
    }
    go_back(g, 1);
}
const Replacement list[] = { {0x40aa00, "panel_place", panel_place}, {0x40b760, "panel_draw", panel_draw} };
Replacements replacements(list, std::size(list));
}
