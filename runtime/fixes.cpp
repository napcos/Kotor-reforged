// Bugs of the original game that show up only on the machines of today
#include "guest.hpp"
#include <algorithm>
#include <cmath>

// The player "stuck" in or after a fight. While the player carries out combat actions the game ignores
// the movement keys; after 0.3 s, and then every 0.1 s, it lets them through for a single frame and
// cancels the actions only if by then the player is faster than 0.25 m/s. The speed grows with the time
// of the frame: enough at 30 or 60 frames a second, too little in the short frames of a fast machine,
// so the actions are never cancelled and the player does not move.
// There, let the key itself count as well as the speed it has given.

// float GetSpeed() of the player's movement; only the player's input (6227e0) asks, in three places
static void get_speed(Guest &g) {
    const u32 back = *at<u32>(g.esp);
    const float *self = at<float>(g.ecx), *caller = at<float>(g.esp + 4);
    float v = std::max(std::fabs(self[0x5c / 4]), std::fabs(self[0x60 / 4]));
    // The place that cancels the actions goes on with: fcomp [0.25]; fnstsw ax; test ah, 41h.
    // The other two (which animation, forget the target) test other bits and want the real speed.
    const u8 *next = at<u8>(back);
    if (next[0] == 0xd8 && next[9] == 0xf6 && next[10] == 0xc4 && next[11] == 0x41)
        v = std::max({v, std::fabs(caller[0x14 / 4]), std::fabs(caller[0x10 / 4])});       // forward, sideways
    g.eip = back; g.esp += 4;
    __asm__ volatile("flds %0" : : "m"(v));
}

// "OK" in a message that never ends. The button sends "accept" to its panel; the panel does what it has to, then passes the key on to its
// active control. When that is the same button they go on for ever, until the stack is full. With the mouse the original seldom makes such
// a button active, but the arrows and the controller do (navigate.cpp), and it stays active also the next time the panel opens.
constexpr u32 EVENT_ACCEPT = 0x27, PANEL_ACTIVE = 0x1c, HANDLE_EVENT = 0x3c;
static struct { u32 panel, button; } accepting;     // a button that now sends the key to its panel
static u32 passing;                                 // a panel that now passes the key on
static void send_event(u32 to, u32 event, u32 on) { call_method(at<u32>(*at<u32>(to))[HANDLE_EVENT / 4], to, event, on); }

// void Accept(button), of all the panels
static void panel_accept(Guest &g) {
    const u32 panel = g.ecx, back = at<u32>(g.esp)[0], button = at<u32>(g.esp)[1], sp = g.esp;
    if (passing != panel) {                         // else the panel has just done it
        const auto before = accepting;
        accepting = {panel, button};
        send_event(panel, EVENT_ACCEPT, 1);
        accepting = before;
    }
    g.eip = back; g.esp = sp + 8;
}
// void HandleEvent(event, on), what all the panels do in the end
static void panel_event(Guest &g) {
    const u32 panel = g.ecx, *a = at<u32>(g.esp), back = a[0], event = a[1], on = a[2], sp = g.esp, active = *at<u32>(panel + PANEL_ACTIVE);
    const bool accept = event == EVENT_ACCEPT && on;
    if (active && !(accept && accepting.panel == panel && accepting.button == active)) {
        const u32 before = passing;
        if (accept) passing = panel;
        send_event(active, event, on);
        passing = before;
    }
    g.eip = back; g.esp = sp + 12;
}

// The box of a name takes the keyboard, and the menus remember which one it is. A panel that closes takes it back only if the box is its
// active control. When it was left for "OK" with the arrows or the controller, the box of a panel that no longer exists went on being
// remembered, and the next panel crashed: take it back whatever is active.
constexpr u32 MANAGER = 0x7a39f4, POINTED = 0x08, TYPING = 0x18, PANEL_CONTROLS = 0x20, GET_ACTIVE = 0x44, SET_POINTED = 0x0c, SET_FOCUS = 0x7c;
static u32 method(u32 object, u32 which) { return at<u32>(*at<u32>(object))[which / 4]; }
static bool has_control(u32 panel, u32 control) {
    const u32 *list = at<u32>(at<u32>(panel + PANEL_CONTROLS)[0]), count = at<u32>(panel + PANEL_CONTROLS)[1];
    return std::find(list, list + count, control) != list + count;
}
// void Closed(), of all the panels
static void panel_closed(Guest &g) {
    const u32 panel = g.ecx, back = *at<u32>(g.esp), sp = g.esp, manager = *at<u32>(MANAGER);
    call_method(guest_function(0x40c150), manager);
    if (const u32 box = *at<u32>(manager + TYPING); box && (has_control(panel, box) || u32(call_method(method(panel, GET_ACTIVE), panel)) == box)) call_method(method(box, SET_FOCUS), box, 0u);
    u32 &pointed = *at<u32>(*at<u32>(panel + 0x18) + POINTED);
    if (const u32 control = pointed; control && has_control(panel, control)) { pointed = 0; call_method(method(control, SET_POINTED), control, 0u); }
    g.eip = back; g.esp = sp + 4;
}

// When the player goes to another program and comes back, the original gives back the screen mode, and on return makes window and graphics
// again: a black screen, a wait, and one more change of window that can leave the game behind. Here the screen mode never changes, so
// do what the original does in a window: only the sound and the clock stop.
// bool IsFullScreen(); the procedure of the window asks only when the front is lost or won
static void is_full_screen(Guest &g) {
    static const u32 procedure = guest_function(0x402800), after = guest_function(0x4036f0);
    const u32 back = *at<u32>(g.esp);
    g.eax = back > procedure && back < after ? 0 : *at<u32>(g.ecx + 0xac);
    g.eip = back; g.esp += 4;
}
static const Replacement list[] = { {0x679750, "GetSpeed", get_speed}, {0x40b640, "panel_accept", panel_accept}, {0x409e60, "panel_event", panel_event},
    {0x40c170, "panel_closed", panel_closed}, {0x44d6d0, "IsFullScreen", is_full_screen} };
static Replacements replacements(list, std::size(list));
