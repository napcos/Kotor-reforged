// The buttons of the controller on the screen, while the player uses it: next to the actions, the portraits and the menus
// during play, and in a line at the bottom in menus and dialogues. They follow the buttons that the player chose, and the
// left shoulder button, while held, shows what the others do with it.
// They are labels of the game that belong to no panel, drawn after all the panels.
#include "display.hpp"
#include "hud.hpp"
#include "launcher.hpp"
#include "menu.hpp"
#include "pad.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

namespace {
constexpr u32 LABEL_SIZE = 0x140, MAKE_LABEL = 0x41acd0, SET_PICTURE = 0x414c00, PICTURE = 0x70, SHOWN = 2, TOP_TABLE = 0x750148;
constexpr int GAP = 4, BUTTON = 23;

struct Prompt { u32 label = 0; std::string shows; };
std::vector<Prompt> made; size_t used;
struct Placed { std::string name; Extent e; };
std::vector<Placed> placed;             // for this frame

u32 name_of(const std::string &text) {
    static const u32 room = guest_alloc(32);
    std::memset(at(room), 0, 32); std::strncpy(at<char>(room), text.c_str(), 16);
    return room;
}
void put(const std::string &name, int x, int y) { const PromptSize s = prompt_size(name); if (s.width) placed.push_back({name, {x, y, s.width, s.height}}); }
std::string button(PadLabels labels, int b) { return std::string("rfp_") + (labels == PAD_PLAYSTATION ? 'p' : labels == PAD_STEAM ? 's' : 'x') + std::to_string(b); }
int width(const std::string &name) { return prompt_size(name).width; }

// The button for a command of the game, with or without the left shoulder button; -1: none
int button_for(int command, bool second) {
    const PadSettings &s = pad_settings();
    for (int b = 0; b < PAD_BUTTONS; b++) if (b != PAD_LB && !(second && (b == PAD_LT || b == PAD_RT)) && pad_actions[s.actions[second][b]].id == command) return b;
    return -1;
}
// The picture to show for it now: the button, or the shoulder button that has to be held first
std::string prompt_for(const PadShown &now, int command) {
    int b = button_for(command, now.second);
    if (b < 0 && !now.second && button_for(command, true) >= 0) b = PAD_LB;
    return b < 0 ? "" : button(now.labels, b);
}
bool shown(u32 control) { return *at<u32>(control + 0x44) & SHOWN; }

void draw_all(u32 how) {
    if (placed.empty()) return;
    used = 0;
    call(guest_function(0x4591b0));
    if (u32(call(guest_function(0x4592f0), 0u, 0u, display().game_width, display().game_height, 0x78d3d8u, 0u, 0x3f800000u))) {
        for (const Placed &p : placed) {
            if (used == made.size()) {
                Prompt n; n.label = guest_alloc(LABEL_SIZE);
                std::memset(at(n.label), 0, LABEL_SIZE);
                call_method(guest_function(MAKE_LABEL), n.label);
                *at<u32>(n.label + 0x44) |= SHOWN;
                u32 &fill = *at<u32>(n.label + PICTURE + 0x1c);
                fill = (fill & ~3u) | 2;                // the picture as large as the label
                made.push_back(n);
            }
            Prompt &l = made[used++];
            if (l.shows != p.name) { call_method(guest_function(SET_PICTURE), l.label + PICTURE, name_of(p.name), 0u); l.shows = p.name; }
            if (std::memcmp(at(l.label + 4), &p.e, sizeof p.e)) {
                static const u32 room = guest_alloc(16);
                *at<Extent>(room) = p.e;
                call_method(at<u32>(*at<u32>(l.label))[1], l.label, room);
            }
            call_method(at<u32>(*at<u32>(l.label))[0x38 / 4], l.label, how);
        }
        call(guest_function(0x459580));
    }
    call(guest_function(0x4592b0));
    placed.clear();
}

// A line of buttons with what they do, from the right side
void line(const PadShown &now, const std::vector<std::pair<std::vector<int>, const char *>> &parts, int right, int bottom) {
    int x = right;
    for (size_t i = parts.size(); i--;) {
        x -= width(parts[i].second); put(parts[i].second, x, bottom - BUTTON);
        for (size_t n = parts[i].first.size(); n--;) { const std::string b = button(now.labels, parts[i].first[n]); x -= width(b) + 2; put(b, x, bottom - BUTTON); }
        x -= 14;
    }
}
u32 manager_of(const Guest &g) { return g.edi; }
bool in_game_menu(u32 manager) {        // with the tabs above
    for (u32 l : {0x88u, 0x94u}) for (i32 i = 0, n = *at<i32>(manager + l + 4); i < n && i < 64; i++) {
        const u32 p = at<u32>(*at<u32>(manager + l))[i];
        if (p && *at<u32>(p) == TOP_TABLE && *at<u32>(p + 0x44) & 4) return true;
    }
    return false;
}

// bool, in the drawing of all the panels: after them, before the pointer
void after_panels(Guest &g) {
    const u32 self = g.ecx, manager = manager_of(g), back = *at<u32>(g.esp), sp = g.esp;
    const PadShown now = pad_shown();
    if (!now.on) placed.clear();
    else if (now.context != IN_PLAY && now.context != IN_FREELOOK) {
        placed.clear();
        // In a menu as large as the screen, the renderer enlarges everything about the middle
        const float zoom = menu_zoom;
        const int w = display().game_width, h = display().game_height, half_w = int(float(w) / 2 / zoom), half_h = int(float(h) / 2 / zoom);
        const int right = w / 2 + half_w - 14, bottom = h / 2 + half_h - 10;
        if (now.context == IN_DIALOG) line(now, {{{PAD_UP, PAD_DOWN}, "rfp_choose"}, {{PAD_A}, "rfp_next"}}, right, bottom);
        else if (now.context == IN_MENU) {
            if (in_game_menu(manager)) line(now, {{{PAD_LB, PAD_RB}, "rfp_tabs"}, {{PAD_X}, "rfp_who"}, {{PAD_A}, "rfp_ok"}, {{PAD_B}, "rfp_back"}}, right, bottom);
            else line(now, {{{PAD_A}, "rfp_ok"}, {{PAD_B}, "rfp_back"}}, right, bottom);
        }
    }
    if (const std::string folder = placed.empty() ? "" : prompts_folder(); !folder.empty()) draw_all(0);
    placed.clear();
    // The original
    const u32 inner = *at<u32>(self + 4);
    u32 answer = 0;
    if (const u32 a = u32(call_method(guest_function(0x644760), inner))) if (const u32 b = *at<u32>(a + 0x40)) answer = u32(call_method(at<u32>(*at<u32>(b))[0x80 / 4], b, 0x106eu)) != 0;
    g.eax = answer; g.eip = back; g.esp = sp + 4;
}
const Replacement list[] = { {0x5ee230, "after_panels", after_panels} };
Replacements replacements(list, std::size(list));
}

std::string prompts_folder() {
    static const std::string made_in = [] {
        if (!pad_settings().enabled || !pad_settings().prompts) return std::string();
        const std::string folder = user_place() + "pad";
        std::error_code e;
        std::filesystem::create_directories(folder, e);
        if (e) { note("no folder %s: no buttons on the screen", folder.c_str()); return std::string(); }
        prompts_draw(folder, float(display().height) / float(display().game_height));
        return folder;
    }();
    return made_in;
}

void prompts_hud(u32 m, const Extent &target) {
    const PadShown now = pad_shown();
    placed.clear();
    // The name of an action goes above the buttons. This is where the game wants its lower end, set when it makes the panel
    static i32 name_end, name_given;
    i32 &end = *at<i32>(m + 0xa454);
    if (end != name_given) name_end = end;
    end = name_given = name_end - (now.on ? BUTTON + 2 : 0);
    if (!now.on) return;
    auto extent = [&](u32 control) { return *at<Extent>(m + control + 4); };
    auto above = [&](const Extent &e, const std::string &p) { put(p, e.left + (e.width - width(p)) / 2, e.top - BUTTON - 2); };
    auto filled = [&](u32 slot) { return shown(m + slot) && *at<u8>(m + slot + 0x1c4 + 0x80 + 0x40); };
    static const int own[] = {232, 234, 238, 236}, others[] = {226, 228, 230};
    for (u32 i = 0; i < 4; i++) if (filled(0x772c + 0x71c * i)) above(extent(0x772c + 0x71c * i), prompt_for(now, own[i]));
    // With the shoulder button, that looks for help, also how to change what is in the slots. In the place of the name
    if (now.second && !pad_choosing() && (std::any_of(own, own + 4, pad_can_choose) || std::any_of(others, others + 3, pad_can_choose))) {
        const Extent e = extent(0x772c); put("rfp_hold", e.left, e.top - 2 * BUTTON - 6);
    }
    if (target.width) {
        auto placed_at = [&](u32 control) { Extent e = extent(0xbc + control); e.left += target.left; e.top += target.top; return e; };
        for (u32 i = 0; i < 3; i++) if (filled(0xbc + 0x54 + 0x71c * i)) {
            Extent e = placed_at(0x54 + 0x71c * i);
            if (!hud_on()) e.top += e.height + BUTTON + 4;         // below, as the name is above
            above(e, prompt_for(now, others[i]));
        }
        // Below the name, or at its side in the original, where the actions are below
        const Extent name = placed_at(0x170c);
        int x = hud_on() ? name.left : name.left + name.width + GAP;
        const int y = hud_on() ? name.top + name.height + GAP : name.top;
        const std::string before = prompt_for(now, 204), after = prompt_for(now, 205), act = prompt_for(now, 239);
        if (!before.empty() || !after.empty()) {
            for (const std::string &b : {before, after}) if (!b.empty()) { put(b, x, y); x += width(b) + 2; }
            put("rfp_target", x, y); x += width("rfp_target") + 12;
        }
        if (!act.empty()) { put(act, x, y); put("rfp_act", x + width(act) + 2, y); }
    }
    static const struct { u32 control; int command; } switches[] = {{0xc0ac, 224}, {0xc360, 207}, {0xc614, 264}};
    for (const auto &s : switches) if (shown(m + s.control)) above(extent(s.control), prompt_for(now, s.command));
    // The next one of the party, next to the first companion
    if (const u32 back = 0x1f88 + 0xea8 * 2 + 0x28; shown(m + back)) {
        const std::string p = prompt_for(now, 206); const Extent e = extent(back);
        if (hud_on()) put(p, e.left - width(p) - GAP, e.top + (e.height - BUTTON) / 2); else above(e, p);
    }
    // The queue of the fight
    if (shown(m + 0x7058)) {
        const std::string all = prompt_for(now, 240), one = prompt_for(now, 245);
        const Extent e = extent(0x7058), first = extent(0x6cd0);
        put(all, hud_on() ? e.left + 2 : e.left - width(all) - GAP, e.top + (e.height - BUTTON) / 2); put(one, first.left + 4, first.top + (first.height - BUTTON) / 2);
    }
    // The menus: each its button, or once the one to hold
    static const struct { u32 control; int command; } menus[] = {{0xb00c, 209}, {0xb1d0, 210}, {0xb394, 211}, {0xb558, 212}, {0xb71c, 213}, {0xb8e0, 214}, {0xbaa4, 215}, {0xbc68, 216}};
    if (!shown(m + 0xb00c)) return;
    bool hold = false;
    const std::string shoulder = button(now.labels, PAD_LB);
    for (const auto &i : menus) {
        const std::string p = prompt_for(now, i.command);
        const Extent e = extent(i.control);
        if (!now.second && p == shoulder) hold = true; else if (!p.empty()) put(p, e.left + (e.width - width(p)) / 2, e.top + e.height + GAP);
    }
    if (hold) { const Extent e = extent(0xb00c); put(shoulder, e.left - width(shoulder) - 10, e.top + (e.height - BUTTON) / 2); }
}
