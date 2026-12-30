// Modern screens: what the program assumes about sizes, replaced.
#include "display.hpp"
#include "files.hpp"
#include "window.hpp"
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <strings.h>

static int setting(const char *name, int otherwise) {      // from [Graphics Options] of swkotor.ini
    FILE *f = fopen(host_path(".\\swkotor.ini").c_str(), "rb");
    if (!f) return otherwise;
    char line[512];
    bool here = false;
    const size_t n = std::strlen(name);
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '[') here = !strncasecmp(line, "[Graphics Options]", 18);
        else if (here && !strncasecmp(line, name, n) && line[n] == '=') { otherwise = std::atoi(line + n + 1); break; }
    }
    fclose(f);
    return otherwise;
}
const Display &display() {
    static const Display made = [] {
        Display d{};
        SDL_DisplayMode m{};
        SDL_GetDesktopDisplayMode(0, &m);
        d.full = setting("FullScreen", 1) != 0;
        d.width = setting("Width", 800); d.height = setting("Height", 600);
        if (const char *size = getenv("KOTOR_WINDOW")) d.full = std::sscanf(size, "%dx%d", &d.width, &d.height) != 2;
        if (window_kind != SDL_WINDOW_VULKAN) d.full = false;       // OpenGL is only for comparisons
        if (d.full && m.w > 0 && m.h > 0) { d.width = m.w; d.height = m.h; }
        d.width = std::max(d.width, 640); d.height = std::max(d.height, 480);
        if (window_kind != SDL_WINDOW_VULKAN) { d.game_width = d.width = std::max(d.width, 800); d.game_height = d.height = std::max(d.height, 600); }
        else {
            d.game_height = 600; d.game_width = (d.width * 600 + d.height / 2) / d.height;
            if (d.game_width < 800) { d.game_width = 800; d.game_height = (d.height * 800 + d.width / 2) / d.width; }
        }
        note("screen %dx%d%s, for the game %dx%d", d.width, d.height, d.full ? ", full" : "", d.game_width, d.game_height);
        return d;
    }();
    return made;
}

// What the game reads from its settings when it starts and after each movie
static u32 size_from_settings(u32 *width, u32 *height, u8 *bits, u32 *frequency) {
    *width = u32(display().game_width); *height = u32(display().game_height); *bits = 32; *frequency = 60;
    return 1;
}
static void do_size_from_settings(Guest &g) {
    *at<u32>(g.ecx + 0x4c0) = 0;        // AllowHighMonitorFrequency
    *at<u32>(0x78d1dc) = 60;
    // The list in the options has one size: show the real one there, in place of the format "%d x %d @ %d Hz"
    snprintf(at<char>(0x758308), 16, "%d x %d", display().width, display().height);
    // Dialogues are shown between two black bars, with the answers in the lower one. The picture is 3/7 of the width high,
    // which on a wide screen leaves no room for them: the bars are at least as high as at 640x480
    const float high = std::min(3.0f / 7.0f, float(display().game_height - 2 * 104) / float(display().game_width));
    *at<float>(0x755788) = high; *at<float>(0x755ae4) = -high;
    stdcall<size_from_settings>(g);
}
// The sizes for the list in the options: the game accepts five, all but one 4:3
static u32 size_is_good(u32 width, u32 height) { return int(width) == display().game_width && int(height) == display().game_height; }

// ---- The interface. Its files give places for 800x600; on a wider screen each part goes to its own side
template <class T> static T part(u32 file, u32 record, u32 name) {
    u32 found = guest_alloc(4);
    T v = T(u32(call_method(guest_function(0x411c90), file, record, name, found, 0u)));
    guest_free(found);
    return v;
}
struct Extent { i32 left, top, width, height; };
static void load_extent(Guest &g) {     // reads EXTENT of a panel or of one of its controls
    u32 *a = at<u32>(g.esp);
    const u32 file = a[1], record = a[2];
    Extent &e = *at<Extent>(g.ecx);
    u32 inner = guest_alloc(4);
    if (u32(call_method(guest_function(0x411a10), file, inner, record, 0x73df18u))) {
        e.left = part<i32>(file, inner, 0x73df10); e.top = part<i32>(file, inner, 0x73df0c);
        e.width = part<i32>(file, inner, 0x73df04); e.height = part<i32>(file, inner, 0x73defc);
    }
    guest_free(inner);
    char name[17] = {};
    if (u32 key = *at<u32>(file + 0x14)) std::memcpy(name, at(key), 16);
    const i32 more = display().game_width - 800, down = display().game_height - 600;
    if (!strncasecmp(name, "mipc28x6", 9) && (more || down)) {
        if (e.width >= 790) { e.width += more; if (e.height >= 590 || e.top > 100) e.height += down; }     // the whole panel, and the room for the arrows at its sides
        else {
            if (e.left >= 544) e.left += more; else if (e.left >= 198 && e.left + e.width > 200) e.left += more / 2;
            if (e.top >= 460) e.top += down;
        }
    }
    // The main menu: the figure and what is behind it are a scene of their own, shown in one of the controls
    if (!strncasecmp(name, "mainmenu", 9)) if (*at<u32>(record) && e.width == 800 && e.height == 600) { e.left -= more / 2; e.width += more; }
    g.eip = a[0]; g.esp += 12;
}

static const Replacement list[] = {
    {0x5f0ce0, "size_from_settings", do_size_from_settings},
    {0x5f0c60, "size_is_good", stdcall<size_is_good>},
    {0x409dc0, "load_extent", load_extent},
};
static Replacements replacements(list, std::size(list));
