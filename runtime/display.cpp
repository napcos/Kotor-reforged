// Modern screens: what the program assumes about sizes, replaced.
#include "display.hpp"
#include "files.hpp"
#include "window.hpp"
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <strings.h>

static std::string setting(const char *file, const char *section, const char *name) {
    FILE *f = fopen(host_path(file).c_str(), "rb");
    if (!f) return "";
    char line[512];
    bool here = false;
    std::string found;
    const size_t n = std::strlen(name), m = std::strlen(section);
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '[') here = !strncasecmp(line + 1, section, m) && line[m + 1] == ']';
        else if (here && !strncasecmp(line, name, n) && line[n] == '=') { line[strcspn(line, "\r\n")] = 0; found = line + n + 1; break; }
    }
    fclose(f);
    return found;
}
static int game_setting(const char *name, int otherwise) { std::string v = setting(".\\swkotor.ini", "Graphics Options", name); return v.empty() ? otherwise : std::atoi(v.c_str()); }

// Our own settings, next to the ones of the game
constexpr const char *OURS = ".\\kotor-reforged.ini";
static int interface_size = 75; static PictureSize wanted{};
static void settings_write() {
    FILE *f = fopen(host_path(OURS).c_str(), "wb");
    if (!f) { note("cannot write the settings"); return; }
    fprintf(f, "[KOTOR Reforged]\r\n; Risoluzione dell'immagine, per esempio 1920x1080. 0x0: quella dello schermo. Si sceglie anche dalle opzioni del gioco\r\nResolution=%dx%d\r\n"
               "; Grandezza di scritte, menu e icone, da 25 a 100. 100: grandi come nel gioco originale a 800x600\r\nInterface=%d\r\n", wanted.width, wanted.height, interface_size);
    fclose(f);
}
static void settings_read() {
    const std::string size = setting(OURS, "KOTOR Reforged", "Resolution"), part = setting(OURS, "KOTOR Reforged", "Interface");
    if (std::sscanf(size.c_str(), "%dx%d", &wanted.width, &wanted.height) != 2 || wanted.width < 320 || wanted.height < 240) wanted = {};
    if (!part.empty()) interface_size = std::clamp(std::atoi(part.c_str()), 25, 100);
    if (size.empty() || part.empty()) settings_write();
}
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
        if (d.full && m.w > 0 && m.h > 0) { d.width = m.w; d.height = m.h; }
        d.width = std::max(d.width, 640); d.height = std::max(d.height, 480);
        if (window_kind != SDL_WINDOW_VULKAN) { d.game_width = d.width = std::max(d.width, 800); d.game_height = d.height = std::max(d.height, 600); }
        else {
            const int lines = std::clamp(60000 / interface_size, 600, std::max(d.height, 600));
            d.game_height = lines; d.game_width = (d.width * lines + d.height / 2) / d.height;
            if (d.game_width < 800) { d.game_width = 800; d.game_height = (d.height * 800 + d.width / 2) / d.width; }
        }
        note("screen %dx%d%s, for the game %dx%d", d.width, d.height, d.full ? ", full" : "", d.game_width, d.game_height);
        return d;
    }();
    return made;
}

std::atomic<float> menu_zoom{1};
static unsigned chosen;
const std::vector<PictureSize> &picture_sizes() {
    static const std::vector<PictureSize> made = [] {
        const Display &d = display();
        std::vector<PictureSize> list;
        for (int h : {600, 720, 768, 900, 1080, 1200, 1440, 1800, 2160, 2880}) if (h <= 2 * d.height && h != d.height) list.push_back({(d.width * h + d.height / 2) / d.height, h});
        list.push_back({d.width, d.height});
        std::sort(list.begin(), list.end(), [](PictureSize a, PictureSize b) { return a.height < b.height; });
        const int height = wanted.height ? wanted.height : d.height;
        for (unsigned i = 0; i < list.size(); i++) if (list[i].height <= height) chosen = i;
        return list;
    }();
    return made;
}
unsigned picture_size() { picture_sizes(); return chosen; }
void picture_size_choose(unsigned n) {
    if (n >= picture_sizes().size() || n == chosen) return;
    chosen = n;
    wanted = picture_sizes()[n];
    if (display().full && wanted.height == display().height) wanted = {};
    note("picture size %dx%d", picture_sizes()[n].width, picture_sizes()[n].height);
    settings_write();
}

// What the game reads from its settings when it starts and after each movie
static u32 size_from_settings(u32 *width, u32 *height, u8 *bits, u32 *frequency) {
    *width = u32(display().game_width); *height = u32(display().game_height); *bits = 32; *frequency = 60 + picture_size();
    return 1;
}
static void do_size_from_settings(Guest &g) {
    // For the game all sizes to choose from are the same one, with another frequency: 60 and the place in the list
    *at<u32>(g.ecx + 0x4c0) = 1;        // AllowHighMonitorFrequency
    *at<u32>(0x78d1dc) = 60 + picture_size();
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
