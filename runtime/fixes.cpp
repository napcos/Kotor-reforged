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
static const Replacement list[] = { {0x679750, "GetSpeed", get_speed}, {0x40b640, "panel_accept", panel_accept}, {0x409e60, "panel_event", panel_event} };
static Replacements replacements(list, std::size(list));
