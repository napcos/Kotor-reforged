// The main interface of the game (its panel "mipc28x6"), with our places and pictures. The controls stay the ones of the
// game, so everything they do is as before. Some places are read when the panel is made, for later: that is why ours are
// given while its file is read, and the pictures when all of it is there.
#include "hud.hpp"
#include "display.hpp"
#include "launcher.hpp"
#include "menu.hpp"
#include "settings.hpp"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace {
// Places in the original
constexpr u32 SET_PICTURE = 0x414c00, SET_FONT = 0x415dd0, SET_COLOR = 0x414e10, SET_TEXT = 0x415e00, MAKE_NAME = 0x406d80;
// In the panel
constexpr u32 TARGET = 0xbc, SLOTS = 0x772c, SLOT = 0x71c, MEMBERS = 0x1f88, MEMBER = 0xea8, SPARE_MEMBER = 0x4b80, LABEL = 0x140;
constexpr u32 NAME = TARGET + 0x15cc, NAME_BACK = TARGET + 0x170c, HEALTH_BACK = TARGET + 0x184c, HEALTH = TARGET + 0x198c;
// In a control: its pictures, and its text
constexpr u32 LABEL_PICTURE = 0x70, LABEL_TEXT = 0xe8, BUTTON_PICTURE = 0x80, BUTTON_LIT = 0xf4, BUTTON_ON = 0x1e0, BUTTON_ON_LIT = 0x254, BUTTON_TEXT = 0x16c, BAR_BACK = 0x7c, BAR = 0xf0;

constexpr int MARGIN = 14, STEP = 42;

u32 name_of(const char *text) {         // the name of a file, as the game keeps it: 16 letters
    static u32 room = guest_alloc(32);
    std::memset(at(room), 0, 32); std::strncpy(at<char>(room), text, 16);
    return room;
}
void picture(u32 inner, const char *name) { call_method(guest_function(SET_PICTURE), inner, name_of(name), 0u); }
void font(u32 text, const char *name) { call_method(guest_function(SET_FONT), text, name_of(name)); }
void color(u32 text, float r, float g, float b) {
    static u32 room = guest_alloc(16);
    float *c = at<float>(room); c[0] = r; c[1] = g; c[2] = b;
    call_method(guest_function(SET_COLOR), text, room);
}
void place(u32 control, Extent e) {
    static u32 room = guest_alloc(16);
    *at<Extent>(room) = e;
    call_method(*at<u32>(*at<u32>(control) + 4), control, room);
}
u32 text_height(u32 label) { return u32(call_method(*at<u32>(*at<u32>(label + 0xd0) + 8), label + 0xd0)); }

struct Slot { int x, y; };
int bar_top() { return display().game_height - MARGIN - hud_sizes.slot_height; }
Slot own_slot(int i) { return {MARGIN + i * STEP, bar_top()}; }
Slot target_slot(int i) { return {MARGIN + 4 * STEP + 12 + i * STEP, bar_top()}; }     // on the screen
}

bool hud_on() { static const bool on = setting(OUR_SETTINGS, "KOTOR Reforged", "Hud", 1) != 0; return on; }

std::string hud_folder() {
    if (!hud_on()) return "";
    namespace fs = std::filesystem;
    static const std::string made = [] {
        const std::string folder = user_place() + "hud";
        std::error_code e;
        fs::create_directories(folder, e);
        if (e) { note("no folder %s: the interface of the game is used", folder.c_str()); return std::string(); }
        hud_draw(folder, float(display().height) / float(display().game_height));
        return folder;
    }();
    return made;
}

// The places, on a screen of game_width by game_height
bool hud_place(const std::string &name, Extent &e) {
    if (!hud_on()) return false;
    const int w = display().game_width, h = display().game_height;
    const HudSizes &z = hud_sizes;
    const Extent map{w - MARGIN - z.map - 4, MARGIN + 4, z.map, z.map}, menu{map.left - 14 - z.menu_width, MARGIN, z.menu_width, z.menu_height};
    const Extent leader{w - MARGIN - z.leader_width, h - MARGIN - z.leader_height, z.leader_width, z.leader_height};
    const Extent queue{std::max((w - z.queue_width) / 2, target_slot(3).x), h - MARGIN - z.queue_height, z.queue_width, z.queue_height};
    auto is = [&](const char *n) { return name == n; };
    auto numbered = [&](const char *n) { const size_t l = std::strlen(n); return name.size() == l + 1 && !name.compare(0, l, n) ? name[l] - '0' : -1; };
    int n;
    // Map and menus
    if (is("LBL_MAPVIEW") || is("BTN_MINIMAP")) { e = map; return true; }
    if (is("LBL_MAP")) { e.left = map.left; e.top = map.top; return true; }
    if (is("LBL_MAPBORDER")) { e = {map.left - 4, map.top - 4, z.map + 8, z.map + 8}; return true; }
    if (is("LBL_ARROW")) { e.left = map.left + (z.map - e.width) / 2; e.top = map.top + (z.map - e.height) / 2; return true; }
    if (is("LBL_MENUBG")) { e = menu; return true; }
    static const char *const menus[] = {"BTN_EQU", "BTN_INV", "BTN_CHAR", "BTN_ABI", "BTN_MSG", "BTN_JOU", "BTN_MAP", "BTN_OPT"};
    for (int i = 0; i < 8; i++) if (is(menus[i])) { e = {menu.left + 3 + 30 * i, menu.top + 2, 30, 30}; return true; }
    static const struct { const char *name; int place; } news[] = {{"LBL_JOURNAL", 0}, {"LBL_CASH", 1}, {"LBL_PLOTXP", 2}, {"LBL_STEALTHXP", 2}, {"LBL_DARKSHIFT", 3}, {"LBL_LIGHTSHIFT", 3}, {"LBL_ITEMRCVD", 4}, {"LBL_ITEMLOST", 5}};
    for (const auto &i : news) if (is(i.name)) { e = {menu.left + menu.width - 32 - 36 * i.place, menu.top + menu.height + 8, 32, 32}; return true; }
    // The target: its name at the top on the left, what to do with it next to our actions. The game
    // draws all of it in a part of the screen that follows the target: ours is the whole screen
    if (is("LBL_NAME")) { e = {MARGIN + 10, MARGIN + 4, z.name_width - 20, z.name_line - 6}; return true; }
    if (is("LBL_NAMEBG")) { e = {MARGIN, MARGIN, z.name_width, z.name_line + 14}; return true; }
    if (is("LBL_HEALTHBG") || is("PB_HEALTH")) { e = {MARGIN + 10, MARGIN + z.name_line, z.name_width - 20, is("PB_HEALTH") ? 14 : 6}; return true; }
    const int own = 4, side = 44, slot_x = (z.slot_width - side) / 2;       // the pictures of the game have an empty edge
    for (int target = 0; target < 2; target++) {
        const std::string kind = target ? "TARGET" : "ACTION";
        auto slot = [&](int i) { return target ? target_slot(i) : own_slot(i); };
        if ((n = numbered(("BTN_" + kind).c_str())) >= 0 && n < own) { const Slot s = slot(n); e = {s.x, s.y, z.slot_width, z.slot_height}; return true; }
        if ((n = numbered(("LBL_" + kind).c_str())) >= 0 && n < own) { const Slot s = slot(n); e = {s.x + slot_x, s.y + (z.slot_height - side) / 2, side, side}; return true; }
        if ((n = numbered(("BTN_" + kind + "UP").c_str())) >= 0 && n < own) { const Slot s = slot(n); e = {s.x, s.y + 2, z.slot_width, 14}; return true; }
        if ((n = numbered(("BTN_" + kind + "DOWN").c_str())) >= 0 && n < own) { const Slot s = slot(n); e = {s.x, s.y + z.slot_height - 16, z.slot_width, 14}; return true; }
    }
    if (is("LBL_ACTIONDESC") || is("LBL_ACTIONDESCBG")) { e = {MARGIN, bar_top() - 28, 300, 22}; return true; }
    // The party, on the right: who leads below, the others above. The first companion is the third for the game
    for (int i = 1; i <= 3; i++) {
        const bool first = i == 1;
        const Extent back = first ? leader : Extent{w - MARGIN - z.friend_width, leader.top - (i == 3 ? 1 : 2) * (z.friend_height + 6), z.friend_width, z.friend_height};
        const int side = first ? 76 : 48, bar = first ? 5 : 4;
        const Extent face{back.left + (back.width - side) / 2, back.top + 5, side, side};
        const std::string d = std::to_string(i);
        if (is(("LBL_BACK" + d).c_str())) { e = back; return true; }
        for (const char *over : {"LBL_CHAR", "BTN_CHAR", "LBL_DISABLE", "LBL_DEBILATATED", "LBL_LVLUPBG", "LBL_LEVELUP"}) if (is((over + d).c_str())) { e = face; return true; }
        if (is(("PB_VIT" + d).c_str())) { e = {face.left - bar - 2, face.top, bar, side}; return true; }
        if (is(("PB_FORCE" + d).c_str())) { e = {face.left + side + 2, face.top, bar, side}; return true; }
        const int small = first ? 16 : 10;
        if (is(("LBL_CMBTEFCTINC" + d).c_str())) { e = {face.left + 2, face.top + side - small - 2, small, small}; return true; }
        if (is(("LBL_CMBTEFCTRED" + d).c_str())) { e = {face.left + side - small - 2, face.top + side - small - 2, small, small}; return true; }
    }
    static const char *const switches[] = {"TB_PAUSE", "TB_SOLO", "TB_STEALTH"};
    for (int i = 0; i < 3; i++) if (is(switches[i])) { e = {leader.left - 8 - 38 * (i + 1) + 4, leader.top + leader.height - 34, 34, 34}; return true; }
    // The fight: what was ordered, and the message above
    if ((n = numbered("LBL_COMBATBG")) > 0) { e = queue; return true; }
    if (is("LBL_QUEUE0")) { e = {queue.left + queue.width - 50, queue.top + 8, 40, 40}; return true; }
    if ((n = numbered("LBL_QUEUE")) > 0) { e = {queue.left + queue.width - 50 - 36 * n, queue.top + 14, 28, 28}; return true; }
    if (is("BTN_CLEARONE")) { e = {queue.left + 4, queue.top + 4, queue.width - 58, 48}; return true; }
    if (is("BTN_CLEARONE2")) { e = {queue.left + queue.width - 54, queue.top + 4, 50, 48}; return true; }
    if (is("BTN_CLEARALL")) { e = {queue.left + 6, queue.top + 54, queue.width - 12, 26}; return true; }
    if (is("LBL_CMBTMODEMSG") || is("LBL_CMBTMSGBG")) {
        const int from = MARGIN + z.name_width + 10, to = menu.left - 10;
        if (to - from >= z.message_width) e = {(from + to - z.message_width) / 2, MARGIN, z.message_width, z.message_height};
        else e = {(w - z.message_width) / 2, MARGIN + z.map + 20, z.message_width, z.message_height};
        return true;
    }
    return false;
}

// The controls of a panel are drawn as they are in its list, where each one also knows its place: gives these ones the same
// places, but in this order
static void draw_order(u32 panel, std::initializer_list<u32> parts) {
    u32 *list = at<u32>(*at<u32>(panel + 0x20));
    const u32 count = *at<u32>(panel + 0x24);
    std::vector<u32> places;
    for (u32 p : parts) for (u32 i = 0; i < count; i++) if (list[i] == p) places.push_back(i);
    if (places.size() != parts.size()) return;
    std::sort(places.begin(), places.end());
    const u32 *place = places.data();
    for (u32 p : parts) { list[*place] = p; *at<u32>(p + 0x50) = *place++; }
}

// The two messages over the play: of the pause, and what people around say
void hud_message(u32 panel, bool pause) {
    if (!hud_on() || hud_folder().empty()) return;
    for (u32 l : {0x64u, 0x1a4u}) if (pause || l == 0x64) {
        font(panel + l + LABEL_TEXT, "rfh_font");
        if (pause && l == 0x64) color(panel + l + LABEL_TEXT, 1, 0.36f, 0.30f); else color(panel + l + LABEL_TEXT, 0.93f, 0.97f, 1);
    }
}

void hud_loaded(u32 m) {
    if (!hud_on() || hud_folder().empty()) return;
    draw_order(m, {m + 0x749c, m + 0x735c});        // the message of the fight over its frame
    auto label = [&](u32 offset, const char *name) { picture(m + offset + LABEL_PICTURE, name); };
    auto button = [&](u32 offset, const char *name, const char *lit) { picture(m + offset + BUTTON_PICTURE, name); picture(m + offset + BUTTON_LIT, lit); };
    auto bar = [&](u32 offset, const char *back, const char *full) { picture(m + offset + BAR_BACK, back); picture(m + offset + BAR, full); };
    label(0x5cc0, "rfh_mapback"); label(0x5f40, "rfh_arrow"); label(0xbe2c, "rfh_menu");
    static const struct { u32 offset; const char *name; } menus[] = {{0xb00c, "equ"}, {0xb1d0, "inv"}, {0xb394, "cha"}, {0xb558, "abi"}, {0xb71c, "msg"}, {0xb8e0, "jou"}, {0xbaa4, "map"}, {0xbc68, "opt"}};
    for (const auto &i : menus) button(i.offset, (std::string("rfh_") + i.name).c_str(), (std::string("rfh_") + i.name + "h").c_str());
    static const struct { u32 offset; const char *name; } switches[] = {{0xc0ac, "pause"}, {0xc360, "solo"}, {0xc614, "stealth"}};
    for (const auto &i : switches) {
        const std::string s = std::string("rfh_") + i.name;
        button(i.offset, (s + "0").c_str(), (s + "1").c_str());
        picture(m + i.offset + BUTTON_ON, (s + "2").c_str()); picture(m + i.offset + BUTTON_ON_LIT, (s + "3").c_str());
    }
    for (u32 i = 0; i < 3; i++) label(0x1bc8 + LABEL * i, "rfh_none");           // the pipes around the portrait and behind the actions
    for (u32 i = 0; i < 3; i++) label(0x675c + LABEL * i, i ? "rfh_none" : "rfh_queue");
    for (u32 i = 0; i < 7; i++) {
        const u32 s = i < 4 ? SLOTS + SLOT * i : TARGET + 0x54 + SLOT * (i - 4);
        button(s, "rfh_slot", "rfh_sloth"); button(s + 0x388, "rfh_up", "rfh_uph"); button(s + 0x54c, "rfh_down", "rfh_downh");
    }
    for (u32 i = 0; i < 4; i++) {
        const u32 p = i < 3 ? MEMBERS + MEMBER * i : SPARE_MEMBER;
        label(p + 0x28, i ? "rfh_member" : "rfh_leader"); bar(p + 0x7a8, "rfh_empty", "rfh_vit"); bar(p + 0x8f8, "rfh_empty", "rfh_force");
    }
    label(NAME_BACK, "rfh_name"); label(HEALTH_BACK, "rfh_empty"); bar(HEALTH, "rfh_none", "rfh_friend");
    label(0x735c, "rfh_none"); label(0x749c, "rfh_message"); label(0xa314, "rfh_text");
    for (u32 l : {NAME, 0xa1d4u, 0x735cu}) { font(m + l + LABEL_TEXT, "rfh_font"); color(m + l + LABEL_TEXT, 0.93f, 0.97f, 1); }
    color(m + 0x735c + LABEL_TEXT, 1, 0.36f, 0.30f);
    font(m + 0x7058 + BUTTON_TEXT, "rfh_small"); color(m + 0x7058 + BUTTON_TEXT, 0.25f, 0.68f, 1);
}

namespace {
void go_back(Guest &g, u32 words) { g.eip = *at<u32>(g.esp); g.esp += 4 + 4 * words; }
void name_place(u32 t, const char *control, u32 offset, int more) { Extent e{}; if (hud_place(control, e)) { (offset == 0x170c ? e.height : e.top) += more; place(t + offset, e); } }
// The name of the target changed. Below the name comes its health, lower when the name takes more lines. The original
// puts all of it, with the actions, as low as the name needs
void target_name(Guest &g) {
    const u32 t = g.ecx, words = at<u32>(g.esp)[1];
    call_method(guest_function(SET_TEXT), t + 0x16b4, words);
    Extent name{}, e;
    const bool ours = hud_place("LBL_NAME", name);
    if (!ours) name = *at<Extent>(t + 0x15d0);
    const int high = int(text_height(t + 0x15cc));
    if (ours) {
        const int more = std::max(high - name.height, 0);
        name.height += more;
        place(t + 0x15cc, name);
        name_place(t, "LBL_NAMEBG", 0x170c, more); name_place(t, "LBL_HEALTHBG", 0x184c, more); name_place(t, "PB_HEALTH", 0x198c, more);
    } else {
        name.height = high;
        place(t + 0x15cc, name); place(t + 0x170c, name);
        const int below = name.top + high;
        e = *at<Extent>(t + 0x1990); e.top = below + *at<u8>(t + 0x1ae8); place(t + 0x198c, e); place(t + 0x184c, e);
        const int move = *at<u8>(t + 0x1ae9) - *at<i32>(t + 0x5c) + below;
        for (u32 i = 0; i < 3; i++) for (u32 part : {0x1c4u, 0u, 0x388u, 0x54cu}) {
            const u32 c = t + 0x54 + SLOT * i + part;
            e = *at<Extent>(c + 4); e.top += move; place(c, e);
        }
    }
    go_back(g, 1);
}
// In every frame: whether the target is a friend, and poisoned. The original gives other pictures to its health and actions
void target_kind(Guest &g) {
    const u32 t = g.ecx, friendly = at<u32>(g.esp)[1], poisoned = at<u32>(g.esp)[2];
    const bool ours = hud_on() && !hud_folder().empty();
    picture(t + 0x198c + BAR, ours ? poisoned ? "rfh_poison" : friendly ? "rfh_friend" : "rfh_enemy" : poisoned ? "POISON_BAR" : friendly ? "FRIEND_BAR" : "ENEMY_BAR");
    if (ours) picture(t + 0x170c + LABEL_PICTURE, friendly ? "rfh_name" : "rfh_namer");
    for (u32 i = 0; i < 3; i++) {
        const u32 b = t + 0x54 + SLOT * i;
        picture(b + BUTTON_PICTURE, ours ? friendly ? "rfh_slot" : "rfh_slotr" : friendly ? "lbl_miscroll_f" : "lbl_miscroll_h");
        if (ours) picture(b + BUTTON_LIT, friendly ? "rfh_sloth" : "rfh_slotrh");
    }
    go_back(g, 2);
}
// Draws the target with its actions, only inside the part of the screen that they follow the target in. Ours stay where they are
void target_draw(Guest &g) {
    const u32 t = g.ecx, how = at<u32>(g.esp)[1];
    if (!(*at<u8>(t + 0x1aec) & 1)) prompts_hud(t - TARGET, {-1, -1, 0, 0});
    else {
        i32 *room = at<i32>(t + 0x15ac);
        if (hud_on()) {
            room[0] = room[1] = 0; room[2] = display().game_width; room[3] = display().game_height;
            i32 *all = at<i32>(t + 0x15bc); all[0] = all[1] = all[3] = 0; all[2] = display().game_width;
        }
        prompts_hud(t - TARGET, *at<Extent>(t + 0x15ac));
        call(guest_function(0x4591b0));
        if (u32(call(guest_function(0x4592f0), room[0], room[1], room[2], room[3], 0x78d3d8u, 0u, 0x3f800000u))) {
            for (u32 c : {0x184cu, 0x170cu, 0x15ccu, 0x198cu}) call_method(at<u32>(*at<u32>(t + c))[0x38 / 4], t + c, how);
            for (u32 i = 0; i < 3; i++) call_method(guest_function(0x685870), t + 0x54 + SLOT * i, how);
            call(guest_function(0x459580));
        }
        call(guest_function(0x4592b0));
    }
    go_back(g, 1);
}
// Where the message of the pause goes: in the original in the corner on the right, ours in the middle below the one of the fight
void pause_place(Guest &g) {
    const u32 m = g.ecx, game = *at<u32>(*at<u32>(0x7a39fc) + 4);
    Extent &e = *at<Extent>(at<u32>(g.esp)[1]);
    if (hud_on()) { e.left = (display().game_width - e.width) / 2; e.top = MARGIN + hud_sizes.message_height + 10; go_back(g, 1); return; }
    e.top = 3;
    const u32 options = u32(call_method(guest_function(0x5ed700), game));
    if (!options || !(*at<u32>(options + 0x14) >> 9 & 1)) e.top += *at<i32>(m + 0xb01c) + *at<i32>(m + 0xb014) - 1;      // below the menus
    e.left = *at<short>(*at<u32>(m + 0x18) + 0x6c) - e.width - 3;
    go_back(g, 1);
}
const Replacement list[] = { {0x685ed0, "hud_target_draw", target_draw}, {0x688db0, "hud_pause_place", pause_place}, {0x685af0, "hud_target_name", target_name}, {0x6859e0, "hud_target_kind", target_kind} };
Replacements replacements(list, std::size(list));
}
