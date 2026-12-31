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
static const Replacement list[] = { {0x679750, "GetSpeed", get_speed} };
static Replacements replacements(list, std::size(list));
