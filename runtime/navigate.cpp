// The menus of the PC game were made for the mouse: in their files many buttons ("OK", "Back", "Advanced") have no neighbours, so arrows never
// arrive there. Where the game has nowhere to go, or would go back to the other end, the nearest control on that side becomes the active one.
#include "navigate.hpp"
#include "menu.hpp"
#include <algorithm>
#include <climits>
#include <vector>

using i16 = int16_t; using i64 = int64_t;

namespace {
constexpr u32 MANAGER = 0x7a39f4, SHOWN = 0x88, MODAL = 0x94;       // lists of panels in it: { items, count }
constexpr u32 EXTENT = 4, PANEL_ACTIVE = 0x1c, PANEL_CONTROLS = 0x20, FLAGS = 0x44, ID = 0x50, LINKS = 0x5c;
constexpr u32 VISIBLE = 2, ENABLED = 8;
constexpr u32 SET_ACTIVE = 0x08, HANDLE_EVENT = 0x3c, AS_SLIDER = 0x64, AS_LIST = 0x70, CAN_BE_ACTIVE = 0x80, EVENT_ACCEPT = 0x27, EVENT_UP = 0x3d, EVENT_DOWN = 0x3e;        // methods
constexpr u32 EDIT_BOX = 0x73eac8, LABEL = 0x73e5b8, HUD = 0x74fc60, TABS = 0x750148;                      // panels: the shoulder buttons change the tabs
constexpr u32 MODEL_VIEW = 0x7533c8, ALIGNMENT = 0x756060;          // controls that only show something
enum Way { UP, LEFT, DOWN, RIGHT };                                 // in the order of the links

struct Items { u32 list, count; u32 operator[](u32 i) const { return at<u32>(list)[i]; } };
Items items(u32 object, u32 offset) { return {at<u32>(object + offset)[0], at<u32>(object + offset)[1]}; }
u32 as(u32 control, u32 method) { return u32(call_method(at<u32>(*at<u32>(control))[method / 4], control)); }
struct List { i32 count; u32 rows, flags; i16 line, selected, scroll; i32 pages; };
List list_of(u32 c) { return {*at<i32>(c + 0x2a0), *at<u32>(c + 0x29c), *at<u32>(c + 0x2bc), *at<i16>(c + 0x2c2), *at<i16>(c + 0x2c6), *at<i16>(c + 0x2c8), *at<i32>(c + 0x160)}; }
bool text(u32 c) { const List l = as(c, AS_LIST) ? list_of(c) : List{}; return l.count > 0 && *at<u32>(*at<u32>(l.rows)) == LABEL; }   // a description, not something to choose from
// The table of pazaak. With the mouse a card is dragged on it; here A plays the one chosen. All the other places for cards only show something.
constexpr u32 PAZAAK = 0x753358, CARD = 0x7531c0, HAND = 0x2de0, CARD_SIZE = 0x31c, PHASE = 0x86d4, END_TURN = 0x6c4c;
u32 table;                                                              // when it is the panel that takes the keys
int hand(u32 c) {                                                       // which card of the player's hand, or -1
    if (!table || c < table + HAND || c > table + HAND + 3 * CARD_SIZE || (c - table - HAND) % CARD_SIZE) return -1;
    return *at<i32>(table + PHASE) == 3 && *at<i32>(c + 0x304) >= 0 ? int((c - table - HAND) / CARD_SIZE) : -1;
}
bool usable(u32 c) {
    if (!c || (*at<u32>(c + FLAGS) & (VISIBLE | ENABLED)) != (VISIBLE | ENABLED) || *at<u32>(c) == MODEL_VIEW || *at<u32>(c) == ALIGNMENT) return false;
    if (table && *at<u32>(c) == CARD) return hand(c) >= 0;
    if (!as(c, AS_LIST)) return as(c, CAN_BE_ACTIVE);
    const List l = list_of(c);          // one to choose from, or a text longer than its box
    return l.count > 0 && (l.pages > 1 || as(*at<u32>(l.rows), CAN_BE_ACTIVE));
}
bool in_panel(u32 panel, u32 control) {
    const Items c = items(panel, PANEL_CONTROLS);
    for (u32 i = 0; i < c.count; i++) if (c[i] == control) return true;
    return false;
}

// The panel that takes the keys
u32 panel_now() {
    const u32 manager = *at<u32>(MANAGER);
    table = 0;
    if (!manager) return 0;
    const Items modal = items(manager, MODAL), shown = items(manager, SHOWN);
    if (modal.count) { const u32 p = modal[modal.count - 1]; table = *at<u32>(p) == PAZAAK ? p : 0; return p; }
    for (u32 i = 0; i < shown.count; i++) {
        const u32 p = shown[i], kind = *at<u32>(p);
        if (!(*at<u32>(p + FLAGS) & 1) || kind == HUD || kind == TABS) continue;
        table = kind == PAZAAK ? p : 0;
        const Items c = items(p, PANEL_CONTROLS);
        for (u32 k = 0; k < c.count; k++) if (usable(c[k])) return p;
    }
    return 0;
}

// How far a control is on that side, or -1
i64 distance(const Extent &from, const Extent &to, Way way, bool wide = false) {
    const bool vertical = way == UP || way == DOWN;
    const i32 a = vertical ? from.top : from.left, a_size = vertical ? from.height : from.width, b = vertical ? to.top : to.left, b_size = vertical ? to.height : to.width;
    const i32 c = vertical ? from.left : from.top, c_size = vertical ? from.width : from.height, d = vertical ? to.left : to.top, d_size = vertical ? to.width : to.height;
    const i32 gap = way == UP || way == LEFT ? a - (b + b_size) : b - (a + a_size);
    if (gap < -std::min(a_size, b_size) / 2) return -1;
    const i32 aside = std::max({0, d - (c + c_size), c - (d + d_size)}), centres = std::abs(2 * d + d_size - 2 * c - c_size) / 2;
    if (!wide && aside > 2 * std::max(gap, 0) + 80) return -1;           // more beside than on that side
    return i64(std::max(gap, 0)) * 4 + i64(aside) * 12 + centres;
}
u32 nearest(u32 panel, u32 from, Way way, bool wide = false) {
    const Items c = items(panel, PANEL_CONTROLS);
    u32 best = 0; i64 least = LLONG_MAX;
    for (u32 i = 0; i < c.count; i++) {
        if (c[i] == from || !usable(c[i])) continue;
        const i64 d = distance(*at<Extent>(from + EXTENT), *at<Extent>(c[i] + EXTENT), way, wide);
        if (d >= 0 && d < least) { least = d; best = c[i]; }
    }
    return best;
}
u32 first(u32 panel, u32 *count = nullptr) {
    const Items c = items(panel, PANEL_CONTROLS);
    u32 best = 0, n = 0;
    for (u32 i = 0; i < c.count; i++) {
        if (!usable(c[i])) continue;
        n++;
        const Extent &e = *at<Extent>(c[i] + EXTENT);
        if (!best || e.top < at<Extent>(best + EXTENT)->top || (e.top == at<Extent>(best + EXTENT)->top && e.left < at<Extent>(best + EXTENT)->left)) best = c[i];
    }
    if (count) *count = n;
    return best;
}
struct { u32 panel, control; } focus;       // what we made active and has no neighbours of its own: the panel itself does not count on it
void go(u32 panel, u32 control) {
    const u32 *l = at<u32>(control + LINKS);
    focus = {panel, (l[0] || l[1] || l[2] || l[3]) && !text(control) ? 0 : control};
    note("menu %x: from %d to %d", *at<u32>(panel), *at<u32>(panel + PANEL_ACTIVE) ? *at<i32>(*at<u32>(panel + PANEL_ACTIVE) + ID) : -1, *at<i32>(control + ID));
    call_method(at<u32>(*at<u32>(panel))[SET_ACTIVE / 4], panel, control, 1);
}

// As the mouse does: some buttons send the key again to their panel, which must not give it back to them
void press(u32 panel, u32 control) {
    u32 &active = *at<u32>(panel + PANEL_ACTIVE);
    const u32 was = active;
    active = 0;
    call_method(at<u32>(*at<u32>(control))[HANDLE_EVENT / 4], control, EVENT_ACCEPT, 1);
    for (u32 l : {SHOWN, MODAL}) {              // unless it is gone; a message may be over it
        const Items p = items(*at<u32>(MANAGER), l);
        for (u32 i = 0; i < p.count; i++) if (p[i] == panel && !active) active = was;
    }
}

// The small arrows beside a value: they are pressed from the value itself
bool step(u32 panel, u32 active, Way way) {
    if (way == UP || way == DOWN) return false;
    const Items c = items(panel, PANEL_CONTROLS);
    const Extent &a = *at<Extent>(active + EXTENT);
    if (a.width < 60) return false;
    for (u32 i = 0; i < c.count; i++) {
        if (c[i] == active || !usable(c[i])) continue;
        const Extent &e = *at<Extent>(c[i] + EXTENT);
        const i32 gap = way == LEFT ? a.left - e.left - e.width : e.left - a.left - a.width;
        if (e.width > 40 || gap < -e.width || gap > 12 || std::abs(2 * e.top + e.height - 2 * a.top - a.height) > a.height) continue;
        press(panel, c[i]);
        return true;
    }
    return false;
}

// Panels that do something of their own with some arrows, besides moving
enum : u32 { UPS = 1 << UP | 1 << DOWN, SIDES = 1 << LEFT | 1 << RIGHT };
constexpr u32 GALAXY = 0x754910, NAME = 0x759f38;
constexpr u32 POWERS = 0x759780, FEATS = 0x7598b0, ABILITIES = 0x755e50;
// Feats and powers are rows of up to three, with a place of their own: { rows, count, .., column, row }
u32 tree_of(u32 panel) {
    switch (*at<u32>(panel)) {
        case POWERS: return panel + 0x19fc;
        case FEATS: return panel + 0x1a08;
        case ABILITIES: {
            const u32 page = *at<u8>(u32(call_method(guest_function(0x5ed690), at<u32>(*at<u32>(0x7a39fc))[1])) + 0xbc0);
            return page == 1 ? panel + 0x3f78 : page == 2 ? panel + 0x3f88 : 0;
        }
        default: return 0;
    }
}
bool tree_ends(u32 tree, Way way) {
    const u32 count = at<u32>(tree)[1], column = *at<u8>(tree + 0xc), row = *at<u8>(tree + 0xd);
    if (row >= count || way == LEFT) return row >= count || !column;
    if (way == RIGHT) return column >= 2 || at<i32>(at<u32>(*at<u32>(tree))[row] + (column + 1) * 0x128 + 0x178)[0] == -1;
    return way == UP ? !row : row == count - 1;
}
u32 own_ways(u32 panel) {
    if (tree_of(panel)) return UPS | SIDES;
    switch (*at<u32>(panel)) {
        case 0x759ea8: case 0x759990: case 0x759c68: return SIDES;                          // portrait, attributes, skills
        case 0x754830: case 0x756b30: case 0x757a78: case 0x757ae8: case 0x757b68: return UPS;      // map, and lists of their own
        case 0x7534c8: return UPS | SIDES;                                                  // how many
        default: return 0;
    }
}

// Panels that take Enter for "OK", or for the row they have chosen, whatever button is active
bool own_accept(u32 panel) {
    static const u32 kinds[] = {0x74ff68, 0x7534c8, 0x754830, 0x755cd0, 0x756f28, 0x7576d0, 0x757940, 0x7579c8, 0x758348, 0x7590a8, POWERS, FEATS, 0x759990, 0x759c68, 0x759ea8};
    return std::find(std::begin(kinds), std::end(kinds), *at<u32>(panel)) != std::end(kinds);
}

// Everything that an arrow may have changed
u64 state(u32 panel) {
    u64 h = 1469598103934665603;
    auto add = [&](u64 v) { h = (h ^ v) * 1099511628211; };
    add(panel); add(*at<u32>(panel + PANEL_ACTIVE));
    const Items c = items(panel, PANEL_CONTROLS);
    for (u32 i = 0; i < c.count; i++) {
        if (!c[i]) continue;
        add(*at<u32>(c[i] + FLAGS));
        if (as(c[i], AS_LIST)) { const List l = list_of(c[i]); add(u16(l.selected)); add(u16(l.scroll)); add(u16(l.line)); add(u32(l.count)); }
        else if (as(c[i], AS_SLIDER)) add(*at<u32>(c[i] + 0x74));
    }
    return h;
}

struct { u32 panel, command; u64 state; } waiting;
Way way_of(u32 command) { static const Way ways[] = {UP, DOWN, LEFT, RIGHT}; return ways[command - COMMAND_UP]; }
}

bool navigate_before(u32 command) {
    waiting.panel = 0;
    const u32 panel = panel_now();
    if (!panel || *at<u32>(panel) == GALAXY) return false;           // there, arrows go from planet to planet
    const u32 active = *at<u32>(panel + PANEL_ACTIVE);
    const bool accept = command == COMMAND_ACCEPT || command == COMMAND_ACCEPT_TOO;
    if (accept) {
        u32 n = 0; const u32 only = active ? 0 : first(panel, &n);
        if (only && n == 1) go(panel, only);
        const u32 ready = *at<u32>(panel + PANEL_ACTIVE);
        if (const int card = ready ? hand(ready) : -1; card >= 0) { call_method(guest_function(0x67ede0), panel, card); if (*at<i32>(panel + PHASE) != 3) go(panel, panel + END_TURN); return true; }
        if (ready && own_accept(panel) && focus.panel == panel && focus.control == ready && usable(ready) && !as(ready, AS_LIST)) { press(panel, ready); return true; }
        if (ready) return false;
        waiting = {panel, command, state(panel)};
        return false;
    }
    const Way way = way_of(command);
    if (const u32 own = own_ways(panel)) {
        if (active && focus.panel == panel && focus.control == active && (!as(active, AS_LIST) || text(active))) {
            if (as(active, AS_LIST) && (way == UP || way == DOWN)) {
                const u64 was = state(panel);
                call_method(at<u32>(*at<u32>(active))[HANDLE_EVENT / 4], active, way == UP ? EVENT_UP : EVENT_DOWN, 1);
                if (state(panel) != was) return true;
            }
            if (const u32 to = nearest(panel, active, way)) go(panel, to);
            return true;
        }
        if (const u32 tree = tree_of(panel); tree && active && in_panel(panel, active) && tree_ends(tree, way))
            if (const u32 to = nearest(panel, active, way)) { go(panel, to); return true; }
        if (own & (1 << way)) return false;
    }
    if (active && usable(active) && in_panel(panel, active)) {
        const Extent &here = *at<Extent>(active + EXTENT);
        bool ours = false;
        if (as(active, AS_LIST)) {              // some lists begin again after the last row
            const List l = list_of(active);
            ours = (l.flags & 0x40) && l.count && ((way == UP && l.selected == 0) || (way == DOWN && l.selected == l.count - 1));
        } else if (!as(active, AS_SLIDER)) {
            auto follow = [&](auto stops) {
                u32 link = at<u32>(active + LINKS)[way];
                for (int i = 0; link && link != active && !stops(link) && i < 100; i++) link = at<u32>(link + LINKS)[way];
                return link == active ? 0 : link;
            };
            const u32 theirs = follow([](u32 c) { return *at<u32>(c + FLAGS) & ENABLED; });    // also one that is not on the screen, as "Cancel" of a message with only "OK"
            const u32 link = follow(usable);
            u32 near = nearest(panel, active, way);
            const i64 far = link ? distance(here, *at<Extent>(link + EXTENT), way) : -1;
            if (!near && link && far < 0 && (way == UP || way == DOWN)) near = nearest(panel, active, way, true);     // not back to the other end while something is left there
            const u32 to = near && (far < 0 || distance(here, *at<Extent>(near + EXTENT), way) < far) ? near : link;
            if (theirs && to != theirs) { if (to) go(panel, to); return true; }
        }
        if (const u32 to = ours ? nearest(panel, active, way) : 0) { go(panel, to); return true; }
    }
    waiting = {panel, command, state(panel)};
    return false;
}

// While the name of the character is asked, the game takes only letters and Enter for its box, also when another control is active
void navigate_typing(u32 command) {
    const u32 panel = panel_now();
    if (!panel || *at<u32>(panel) != NAME) return;
    const u32 active = *at<u32>(panel + PANEL_ACTIVE);
    if (!active || !in_panel(panel, active)) return;
    if (command != COMMAND_ACCEPT) { if (const u32 to = nearest(panel, active, way_of(command))) go(panel, to); }
    else if (*at<u32>(active) != EDIT_BOX) press(panel, active);
}

void navigate_after() {
    const auto was = waiting;
    waiting.panel = 0;
    if (!was.panel || panel_now() != was.panel || state(was.panel) != was.state) return;
    const u32 active = *at<u32>(was.panel + PANEL_ACTIVE);
    if (!active || was.command == COMMAND_ACCEPT || was.command == COMMAND_ACCEPT_TOO) { if (const u32 c = active ? 0 : first(was.panel)) go(was.panel, c); return; }
    if (!in_panel(was.panel, active)) return;
    const Way way = way_of(was.command);
    if (as(active, AS_SLIDER)) {
        const Extent &e = *at<Extent>(active + EXTENT);
        if ((e.height > e.width) == (way == UP || way == DOWN)) return;         // this moves it, also at its end
    }
    if (step(was.panel, active, way)) return;
    if (const u32 to = nearest(was.panel, active, way)) go(was.panel, to);
}
