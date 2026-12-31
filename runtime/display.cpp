// Modern screens: what the program assumes about sizes, replaced.
#include "display.hpp"
#include "files.hpp"
#include "hud.hpp"
#include "menu.hpp"
#include "settings.hpp"
#include "window.hpp"
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <strings.h>

static int game_setting(const char *name, int otherwise) { return setting(GAME_SETTINGS, "Graphics Options", name, otherwise); }

// ---- Formats and sizes
const Format formats[4] = {{"Screen", 0, 0}, {"16:9", 16, 9}, {"16:10", 16, 10}, {"21:9", 64, 27}};
int format_from_settings() {
    const std::string s = setting(OUR_SETTINGS, "KOTOR Reforged", "Format");
    for (int i = 1; i < 4; i++) if (s == formats[i].name) return i;
    return 0;
}
// Screens sold as 21:9 are from 2.33 to 2.4, and 1366x768 is no true 16:9
bool of_format(PictureSize s, int f) { return !f || std::abs(double(s.width) * formats[f].height / (double(s.height) * formats[f].width) - 1) < 0.02; }
PictureSize largest_picture(int f, PictureSize screen) {
    if (of_format(screen, f)) return screen;
    const int w = formats[f].width, h = formats[f].height;
    if (screen.width * h > screen.height * w) return {(screen.height * w + h / 2) / h, screen.height};
    return {screen.width, (screen.width * h + w / 2) / w};
}
std::vector<PictureSize> sizes_of_format(int f, PictureSize screen) {
    static const std::vector<PictureSize> known[4] = {{},
        {{1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3200, 1800}, {3840, 2160}, {5120, 2880}, {7680, 4320}},
        {{1280, 800}, {1440, 900}, {1680, 1050}, {1920, 1200}, {2560, 1600}, {2880, 1800}, {3840, 2400}, {5120, 3200}},
        {{1720, 720}, {2560, 1080}, {3440, 1440}, {3840, 1600}, {5120, 2160}, {6880, 2880}}};
    std::vector<PictureSize> list;
    const PictureSize whole = largest_picture(f, screen);
    if (f) { for (PictureSize s : known[f]) if (s.height <= 2 * screen.height && s.height != whole.height) list.push_back(s); }
    else for (int h : {600, 720, 768, 900, 1080, 1200, 1440, 1800, 2160, 2880}) if (h <= 2 * screen.height && h != screen.height) list.push_back({(screen.width * h + screen.height / 2) / screen.height, h});
    list.push_back(whole);
    std::sort(list.begin(), list.end(), [](PictureSize a, PictureSize b) { return a.height < b.height; });
    return list;
}

// Our own settings, next to the ones of the game
static int interface_size = 75, format, next_format; static PictureSize wanted{};
static void settings_write() {
    settings_change(OUR_SETTINGS, "KOTOR Reforged", {{"Format", formats[next_format].name}, {"Resolution", std::to_string(wanted.width) + "x" + std::to_string(wanted.height)}, {"Interface", std::to_string(interface_size)}});
}
static void settings_read() {
    format = next_format = format_from_settings();
    const std::string size = setting(OUR_SETTINGS, "KOTOR Reforged", "Resolution"), part = setting(OUR_SETTINGS, "KOTOR Reforged", "Interface");
    if (std::sscanf(size.c_str(), "%dx%d", &wanted.width, &wanted.height) != 2 || wanted.width < 320 || wanted.height < 240) wanted = {};
    if (!part.empty()) interface_size = std::clamp(std::atoi(part.c_str()), 25, 100);
    if (size.empty() || part.empty()) settings_write();
}
static PictureSize screen;
const Display &display() {
    static const Display made = [] {
        Display d{};
        SDL_DisplayMode m{};
        SDL_GetDesktopDisplayMode(0, &m);
        d.full = game_setting("FullScreen", 1) != 0;
        settings_read();
        d.width = game_setting("Width", 800); d.height = game_setting("Height", 600);
        if (wanted.width) { d.width = wanted.width; d.height = wanted.height; }
        if (const char *size = getenv("KOTOR_WINDOW")) d.full = std::sscanf(size, "%dx%d", &d.width, &d.height) != 2;
        if (window_kind != SDL_WINDOW_VULKAN) d.full = false;       // OpenGL is only for comparisons
        screen = {m.w, m.h};
        if (m.w <= 0 || m.h <= 0) screen = {d.width, d.height};
        // The whole screen, or as much of it as the format fills: the rest stays black
        if (d.full) { const PictureSize s = largest_picture(format, screen); d.width = s.width; d.height = s.height; }
        else if (!getenv("KOTOR_WINDOW") && format && !wanted.width) { const PictureSize s = largest_picture(format, screen); d.width = s.width; d.height = s.height; }
        else if (!getenv("KOTOR_WINDOW") && !of_format({d.width, d.height}, format)) d.width = (d.height * formats[format].width + formats[format].height / 2) / formats[format].height;
        d.width = std::max(d.width, 640); d.height = std::max(d.height, 480);
        d.window_width = d.full ? screen.width : d.width; d.window_height = d.full ? screen.height : d.height;
        if (window_kind != SDL_WINDOW_VULKAN) { d.game_width = d.width = std::max(d.width, 800); d.game_height = d.height = std::max(d.height, 600); }
        else {
            const int lines = std::clamp(60000 / interface_size, 600, std::max(d.height, 600));
            d.game_height = lines; d.game_width = (d.width * lines + d.height / 2) / d.height;
            if (d.game_width < 800) { d.game_width = 800; d.game_height = (d.height * 800 + d.width / 2) / d.width; }
        }
        // 1280 wide and neither 960 nor 1024 high, as on any 16:10 screen, the original finds no file for its tooltips and stops at the start
        if (d.game_width == 1280 && d.game_height != 960 && d.game_height != 1024) d.game_width++;
        note("screen %dx%d%s, for the game %dx%d", d.width, d.height, d.full ? ", full" : "", d.game_width, d.game_height);
        return d;
    }();
    return made;
}

std::atomic<float> menu_zoom{1};
static unsigned chosen, next_chosen;
static unsigned place_of_size(const std::vector<PictureSize> &list, int height) {
    unsigned n = 0;
    for (unsigned i = 0; i < list.size(); i++) if (list[i].height <= height) n = i;
    return n;
}
const std::vector<PictureSize> &picture_sizes() {
    static const std::vector<PictureSize> made = [] {
        const Display &d = display();
        std::vector<PictureSize> list = sizes_of_format(format, d.full ? screen : PictureSize{d.width, d.height});
        chosen = place_of_size(list, wanted.height ? wanted.height : d.height);
        return list;
    }();
    return made;
}
unsigned picture_size() { picture_sizes(); return chosen; }

static std::vector<PictureSize> next_sizes;
int format_chosen() { display(); return next_format; }
const std::vector<PictureSize> &offered_sizes() { return format_chosen() == format ? picture_sizes() : next_sizes; }
unsigned offered_size() { return format_chosen() == format ? picture_size() : next_chosen; }
void format_choose(int f) {
    if (f == format_chosen()) return;
    const PictureSize now = picture_sizes()[picture_size()];
    next_format = f;
    if (f == format) wanted = display().full && now.height == display().height ? PictureSize{} : now;
    else {
        wanted = {};
        const PictureSize whole = largest_picture(f, screen);
        next_sizes = sizes_of_format(f, screen); next_chosen = place_of_size(next_sizes, whole.height);
        if (!display().full && !f) wanted = whole;
    }
    note("format %s from the next start", formats[f].name);
    *at<u32>(0x78d1dc) = 60 + offered_size();       // the line of the list that is lit
    settings_write();
}
void offered_size_choose(unsigned n) {
    if (n >= offered_sizes().size() || n == offered_size()) return;
    const bool now = next_format == format;
    (now ? chosen : next_chosen) = n;
    wanted = offered_sizes()[n];
    if (display().full && wanted.height == largest_picture(next_format, screen).height) wanted = {};
    note("picture size %dx%d%s", offered_sizes()[n].width, offered_sizes()[n].height, now ? "" : " from the next start");
    settings_write();
}

// What the game reads from its settings when it starts and after each movie
static u32 size_from_settings(u32 *width, u32 *height, u8 *bits, u32 *frequency) {
    *width = u32(display().game_width); *height = u32(display().game_height); *bits = 32; *frequency = 60 + offered_size();
    return 1;
}
static void do_size_from_settings(Guest &g) {
    // For the game all sizes to choose from are the same one, with another frequency: 60 and the place in the list
    *at<u32>(g.ecx + 0x4c0) = 1;        // AllowHighMonitorFrequency
    *at<u32>(0x78d1dc) = 60 + offered_size();
    *at<u32>(0x7bb860) = 1;             // AllowSoftShadows, for a card with the ATI extensions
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
static std::string control_name(u32 file, u32 record) {
    static const u32 room = guest_alloc(48);        // the string that comes out, an empty one, and whether it was found
    std::memset(at(room), 0, 48);
    call_method(guest_function(0x5b3190), room + 16);
    call_method(guest_function(0x411ec0), file, room, record, 0x73e470u, room + 32, room + 16);
    const char *s = at<char>(u32(call_method(guest_function(0x5e5670), room)));
    std::string name = s ? s : "";
    call_method(guest_function(0x5e5c20), room); call_method(guest_function(0x5e5c20), room + 16);
    return name;
}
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
    menu_extent(name, e);
    const i32 more = display().game_width - 800, down = display().game_height - 600;
    if (!strncasecmp(name, "mipc28x6", 9) && hud_place(control_name(file, record), e)) {}
    else if (!strncasecmp(name, "mipc28x6", 9) && (more || down)) {
        if (e.width >= 790) { e.width += more; if (e.height >= 590 || e.top > 100) e.height += down; }     // the whole panel, and the room for the arrows at its sides
        else {
            if (e.left >= 544) e.left += more; else if (e.left >= 198 && e.left + e.width > 200) e.left += more / 2;
            if (e.top >= 460) e.top += down;
        }
    }
    // The main menu: the figure and what is behind it are a scene of their own, shown in one of the controls
    if (!strncasecmp(name, "mainmenu", 9)) if (*at<u32>(record) && e.width == 800 && e.height == 600) {
        const i32 wide = std::max(display().game_width * 600 / display().game_height - 800, 0);
        e.left -= wide / 2; e.width += wide;
    }
    g.eip = a[0]; g.esp += 12;
}

// The name of a key in a message, from the texts of the game, so in its language: the original asks the system
static void key_name(Guest &g) {
    u32 *a = at<u32>(g.esp);
    const u32 row = a[2] - 6;       // of bindablekeys.2da
    if (row > 84) { g.eax = u32(call_method(guest_function(0x5df640), *at<u32>(0x7a39e4), a[1], a[2])); g.eip = a[0]; g.esp += 12; return; }
    a[2] = 48060 + (row < 19 ? row : row < 20 ? 18 : row < 22 ? 19 : row < 24 ? 20 : row - 3);
    g.ecx = *at<u32>(0x7a3a08); g.eip = guest_function(0x41e8f0);
}

static const Replacement list[] = {
    {0x5f4df0, "key_name", key_name},
    {0x5f0ce0, "size_from_settings", do_size_from_settings},
    {0x5f0c60, "size_is_good", stdcall<size_is_good>},
    {0x409dc0, "load_extent", load_extent},
};
static Replacements replacements(list, std::size(list));
