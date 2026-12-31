// Conversations. The original shows them on two black bars: the words of the other above, the answers below. Here the picture
// stays whole, and the words are in boxes at the bottom like the ones of our menus: what is said, and under it the answers.
#include "talk.hpp"
#include "display.hpp"
#include "menu.hpp"
#include "menus.hpp"
#include <algorithm>
#include <cstring>

namespace {
constexpr u32 TALK = 0x755800, SPEECH = 0x755790, BARS = 0x755a78;             // tables of the panels
constexpr u32 PLACE = 0x40a5a0, SPEECH_PANEL = 0x1dfc, MESSAGE = 0x1ca4, ANSWERS = 0x19c4, ANSWER = 0x70, ANSWER_SIZE = 0x140, COUNT = 0x6c, SAID = 0x64;      // in the first of them
constexpr u32 WORDS = 0xd0, FLAGS = 0x44, SHOWN = 2, BARS_WHICH = 0x84;
constexpr int PAD_X = 18, PAD_Y = 12, GAP = 8, ABOVE = 26;
u32 talk;

int margin() { const int w = display().game_width; return std::max((w - std::min(w - 48, 860)) / 2 + PAD_X, 48); }
bool same(const Extent &a, const Extent &b) { return !std::memcmp(&a, &b, sizeof a); }
void place(u32 control, Extent e, u32 function) {
    if (same(*at<Extent>(control + 4), e)) return;
    static const u32 room = guest_alloc(sizeof(Extent));
    *at<Extent>(room) = e;
    call_method(function, control, room);
}
void place_panel(u32 p, Extent e) { place(p, e, guest_function(PLACE)); }
void place_part(u32 c, Extent e) { place(c, e, at<u32>(*at<u32>(c))[1]); }
int words_height(u32 label) { const u32 t = label + WORDS; return i32(u32(call_method(at<u32>(*at<u32>(t))[2], t))); }
bool shown(u32 c) { return *at<u32>(c + FLAGS) & SHOWN; }

// All the boxes, from the bottom up
void arrange(u32 p) {
    const int left = margin() - PAD_X, wide = display().game_width - 2 * left, inside = wide - 2 * PAD_X;
    int bottom = display().game_height - ABOVE;
    const auto frames = menus_frames(p);
    auto box = [&](u32 panel, int tall, u32 frame) {
        place_panel(panel, {left, bottom - tall - 2 * PAD_Y, wide, tall + 2 * PAD_Y});
        if (frame) { *at<u32>(frame + 0x18) = panel; place_part(frame, {0, 0, wide, tall + 2 * PAD_Y}); }
        bottom -= tall + 2 * PAD_Y + GAP;
    };
    const u32 answers = p + ANSWERS, message = p + MESSAGE;
    if (shown(answers)) {
        int tall = 0;
        for (u32 i = 0; i < std::min(*at<u32>(p + COUNT), 20u); i++) if (const u32 a = p + ANSWER + ANSWER_SIZE * i; at<Extent>(a + 4)->height > 0) tall += at<Extent>(a + 4)->height;
        tall = std::clamp(tall, 20, 200);
        box(p, tall, frames.size() > 0 ? frames[0] : 0);
        place_part(answers, {PAD_X, PAD_Y, inside, tall});
    } else if (shown(message)) {
        const int tall = std::max(words_height(message), 20);
        box(p, tall, frames.size() > 0 ? frames[0] : 0);
        place_part(message, {PAD_X, PAD_Y, inside, tall});
    }
    if (const u32 s = *at<u32>(p + SPEECH_PANEL); s && shown(answers)) {
        const u32 label = s + SAID;
        const int tall = std::max(words_height(label), 20);
        box(s, tall, frames.size() > 1 ? frames[1] : 0);
        place_part(label, {PAD_X, PAD_Y, inside, tall});
    }
}

// The room at the sides and above that the original leaves on the bars
void margins(Guest &g) {
    const u32 *a = at<u32>(g.esp);
    int side = 0x30;
    if (menus_on() && guest_readable(g.esi, 4) && (*at<u32>(g.esi) == TALK || *at<u32>(g.esi) == SPEECH)) side = margin();
    *at<i32>(a[1]) = side; *at<i32>(a[2]) = 0x24;
    g.eip = a[0]; g.esp += 12;
}
const Replacement list[] = { {0x409ee0, "talk_margins", margins} };
Replacements replacements(list, std::size(list));
}

bool talk_draw(u32 panel, u32 &frame) {
    const u32 table = *at<u32>(panel);
    if (table == BARS) return *at<u32>(panel + BARS_WHICH) == 3;            // not one of the two bars, but the picture that goes dark
    if (table == TALK) { talk = panel; arrange(panel); const auto f = menus_frames(panel); frame = f.empty() || !(shown(panel + ANSWERS) || shown(panel + MESSAGE)) ? 0 : f[0]; }
    if (table == SPEECH && talk && *at<u32>(talk) == TALK && *at<u32>(talk + SPEECH_PANEL) == panel) { arrange(talk); const auto f = menus_frames(talk); frame = f.size() < 2 ? 0 : f[1]; }
    return true;
}
bool is_talk(u32 panel) { return *at<u32>(panel) == TALK || *at<u32>(panel) == SPEECH || *at<u32>(panel) == BARS; }
