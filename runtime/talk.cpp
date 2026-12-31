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
constexpr u32 PLACE = 0x40a5a0, SPEECH_PANEL = 0x1dfc, MESSAGE = 0x1ca4, ANSWERS = 0x19c4, ANSWER = 0x70, ANSWER_SIZE = 0x140, COUNT = 0x6c, SAID = 0x64, COLOR = 0x414e10;      // in the first of them
constexpr u32 WORDS = 0xd0, WRITTEN = 0xe8, FLAGS = 0x44, SHOWN = 2, BARS_WHICH = 0x84;
constexpr int PAD_X = 18, PAD_Y = 14, GAP = 6, ABOVE = 26;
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
// Scenes where nobody speaks are lines too, with no words or only spaces
bool says(u32 label) {
    if (!words_height(label)) return false;
    const u32 words = *at<u32>(label + WRITTEN), size = *at<u32>(label + WRITTEN + 4);
    if (!words) return true;                // height, but not from a string: from the texts of the game by number
    for (u32 i = 0; i < size; i++) { const u8 c = *at<u8>(words + i); if (!c) break; if (c > ' ' && c != 0xa0) return true; }
    return false;
}
bool shown(u32 c) { return *at<u32>(c + FLAGS) & SHOWN; }

void look(u32 label) {       // white words
    static const u32 white = [] { const u32 p = guest_alloc(12); const float c[3] = {0.92f, 0.96f, 1}; std::memcpy(at(p), c, 12); return p; }();
    const u32 words = label + WRITTEN;
    if (std::memcmp(at(words + 0x1c), at(white), 12)) call_method(guest_function(COLOR), words, white);
}
// One box at the bottom: what is said, and under it the answers in a box of their own. The words of the other are in a second
// panel, drawn over the first
void arrange(u32 p) {
    const int left = margin() - PAD_X, wide = display().game_width - 2 * left, inside = wide - 2 * PAD_X, floor = display().game_height - ABOVE;
    const u32 answers = p + ANSWERS, message = p + MESSAGE, speech = *at<u32>(p + SPEECH_PANEL);
    const auto frames = menus_frames(p);
    look(message);
    if (speech) look(speech + SAID);
    auto box = [&](int tall) {
        place_panel(p, {left, floor - tall, wide, tall});
        if (!frames.empty()) place_part(frames[0], {0, 0, wide, tall});
        return floor - tall;
    };
    if (shown(answers)) {
        int tall = 0;
        for (u32 i = 0; i < std::min(*at<u32>(p + COUNT), 20u); i++) tall += std::max(at<Extent>(p + ANSWER + ANSWER_SIZE * i + 4)->height, 0);
        tall = std::clamp(tall, 20, 200);
        const int said = speech && says(speech + SAID) ? std::max(words_height(speech + SAID), 20) : 0, before = said ? PAD_Y + said + GAP : 0;
        const int top = box(before + tall + 2 * PAD_Y);
        place_part(answers, {PAD_X, before + PAD_Y, inside, tall});
        if (frames.size() > 1) place_part(frames[1], {PAD_X - 10, before + PAD_Y - 6, inside + 20, tall + 12});
        if (speech) { place_panel(speech, {left, top, wide, before}); place_part(speech + SAID, {PAD_X, PAD_Y, inside, said}); }
    } else if (shown(message) && says(message)) {
        const int tall = std::max(words_height(message), 20);
        box(tall + 2 * PAD_Y);
        place_part(message, {PAD_X, PAD_Y, inside, tall});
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

bool talk_draw(u32 panel, int &frames) {
    const u32 table = *at<u32>(panel);
    frames = 0;
    if (table == BARS) return *at<u32>(panel + BARS_WHICH) == 3;            // not one of the two bars, but the picture that goes dark
    if (table == TALK) { talk = panel; arrange(panel); frames = shown(panel + ANSWERS) ? 2 : shown(panel + MESSAGE) && says(panel + MESSAGE) ? 1 : 0; }
    else if (talk && *at<u32>(talk) == TALK && *at<u32>(talk + SPEECH_PANEL) == panel) arrange(talk);
    return true;
}
bool is_talk(u32 panel) { return *at<u32>(panel) == TALK || *at<u32>(panel) == SPEECH || *at<u32>(panel) == BARS; }
