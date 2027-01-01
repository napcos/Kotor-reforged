// user32, gdi32 and imm32 for a program with one or two windows, and DirectInput, on SDL 2.
#include "curtain.hpp"
#include "display.hpp"
#include "menu.hpp"
#include "pad.hpp"
#include "window.hpp"
#include <SDL.h>
#include <cmath>
#include <algorithm>
#include <deque>
#include <map>
#include <mutex>
#include <vector>

struct Message { u32 window, message, wparam, lparam, time; i32 x, y; };
struct Queued { Message m; u32 thread; };      // each thread gets the messages of the windows it made
struct Rect { i32 left, top, right, bottom; };
struct Point { i32 x, y; };

namespace {
struct Window { SDL_Window *sdl = nullptr; u32 thread = 0, procedure = 0, style = 0, ex_style = 0, user = 0; Rect place{}; std::string title; bool shown = false, active = false; i32 format = 1; };
std::map<std::string, u32> classes;
std::map<u32, Window> windows;
u32 next_window = 0x10010, main_window;
std::recursive_mutex lock;
#ifndef _WIN32
std::recursive_mutex video;
#endif
std::deque<Queued> queue;
i32 mouse_x, mouse_y;
int cursor_count, mode_width, mode_height;
u32 focus_lost;                         // when; 0: not lost
u32 cursor = 0x10003;

Window *find(u32 h) { std::lock_guard<std::recursive_mutex> g(lock); auto i = windows.find(h); return i == windows.end() ? nullptr : &i->second; }
u32 send(u32 h, u32 message, u32 w, u32 l) { Window *p = find(h); return p && p->procedure ? u32(call(p->procedure, h, message, w, l)) : 0; }
void post(u32 h, u32 message, u32 w = 0, u32 l = 0) { std::lock_guard<std::recursive_mutex> g(lock); Window *p = find(h); queue.push_back({{h, message, w, l, SDL_GetTicks(), mouse_x, mouse_y}, p ? p->thread : guest->id}); }
u32 xy(i32 x, i32 y) { return u32(x & 0xffff) | u32(y) << 16; }

// ---- Keys: SDL scan code to DirectInput code and to the Windows virtual key
struct Key { int sdl; u8 dik, vk; };
const Key keys[] = {
    {SDL_SCANCODE_ESCAPE, 0x01, 0x1b}, {SDL_SCANCODE_1, 0x02, '1'}, {SDL_SCANCODE_2, 0x03, '2'}, {SDL_SCANCODE_3, 0x04, '3'}, {SDL_SCANCODE_4, 0x05, '4'},
    {SDL_SCANCODE_5, 0x06, '5'}, {SDL_SCANCODE_6, 0x07, '6'}, {SDL_SCANCODE_7, 0x08, '7'}, {SDL_SCANCODE_8, 0x09, '8'}, {SDL_SCANCODE_9, 0x0a, '9'},
    {SDL_SCANCODE_0, 0x0b, '0'}, {SDL_SCANCODE_MINUS, 0x0c, 0xbd}, {SDL_SCANCODE_EQUALS, 0x0d, 0xbb}, {SDL_SCANCODE_BACKSPACE, 0x0e, 0x08}, {SDL_SCANCODE_TAB, 0x0f, 0x09},
    {SDL_SCANCODE_Q, 0x10, 'Q'}, {SDL_SCANCODE_W, 0x11, 'W'}, {SDL_SCANCODE_E, 0x12, 'E'}, {SDL_SCANCODE_R, 0x13, 'R'}, {SDL_SCANCODE_T, 0x14, 'T'},
    {SDL_SCANCODE_Y, 0x15, 'Y'}, {SDL_SCANCODE_U, 0x16, 'U'}, {SDL_SCANCODE_I, 0x17, 'I'}, {SDL_SCANCODE_O, 0x18, 'O'}, {SDL_SCANCODE_P, 0x19, 'P'},
    {SDL_SCANCODE_LEFTBRACKET, 0x1a, 0xdb}, {SDL_SCANCODE_RIGHTBRACKET, 0x1b, 0xdd}, {SDL_SCANCODE_RETURN, 0x1c, 0x0d}, {SDL_SCANCODE_LCTRL, 0x1d, 0x11},
    {SDL_SCANCODE_A, 0x1e, 'A'}, {SDL_SCANCODE_S, 0x1f, 'S'}, {SDL_SCANCODE_D, 0x20, 'D'}, {SDL_SCANCODE_F, 0x21, 'F'}, {SDL_SCANCODE_G, 0x22, 'G'},
    {SDL_SCANCODE_H, 0x23, 'H'}, {SDL_SCANCODE_J, 0x24, 'J'}, {SDL_SCANCODE_K, 0x25, 'K'}, {SDL_SCANCODE_L, 0x26, 'L'}, {SDL_SCANCODE_SEMICOLON, 0x27, 0xba},
    {SDL_SCANCODE_APOSTROPHE, 0x28, 0xde}, {SDL_SCANCODE_GRAVE, 0x29, 0xc0}, {SDL_SCANCODE_LSHIFT, 0x2a, 0x10}, {SDL_SCANCODE_BACKSLASH, 0x2b, 0xdc},
    {SDL_SCANCODE_Z, 0x2c, 'Z'}, {SDL_SCANCODE_X, 0x2d, 'X'}, {SDL_SCANCODE_C, 0x2e, 'C'}, {SDL_SCANCODE_V, 0x2f, 'V'}, {SDL_SCANCODE_B, 0x30, 'B'},
    {SDL_SCANCODE_N, 0x31, 'N'}, {SDL_SCANCODE_M, 0x32, 'M'}, {SDL_SCANCODE_COMMA, 0x33, 0xbc}, {SDL_SCANCODE_PERIOD, 0x34, 0xbe}, {SDL_SCANCODE_SLASH, 0x35, 0xbf},
    {SDL_SCANCODE_RSHIFT, 0x36, 0x10}, {SDL_SCANCODE_KP_MULTIPLY, 0x37, 0x6a}, {SDL_SCANCODE_LALT, 0x38, 0x12}, {SDL_SCANCODE_SPACE, 0x39, 0x20}, {SDL_SCANCODE_CAPSLOCK, 0x3a, 0x14},
    {SDL_SCANCODE_F1, 0x3b, 0x70}, {SDL_SCANCODE_F2, 0x3c, 0x71}, {SDL_SCANCODE_F3, 0x3d, 0x72}, {SDL_SCANCODE_F4, 0x3e, 0x73}, {SDL_SCANCODE_F5, 0x3f, 0x74},
    {SDL_SCANCODE_F6, 0x40, 0x75}, {SDL_SCANCODE_F7, 0x41, 0x76}, {SDL_SCANCODE_F8, 0x42, 0x77}, {SDL_SCANCODE_F9, 0x43, 0x78}, {SDL_SCANCODE_F10, 0x44, 0x79},
    {SDL_SCANCODE_NUMLOCKCLEAR, 0x45, 0x90}, {SDL_SCANCODE_SCROLLLOCK, 0x46, 0x91}, {SDL_SCANCODE_KP_7, 0x47, 0x67}, {SDL_SCANCODE_KP_8, 0x48, 0x68}, {SDL_SCANCODE_KP_9, 0x49, 0x69},
    {SDL_SCANCODE_KP_MINUS, 0x4a, 0x6d}, {SDL_SCANCODE_KP_4, 0x4b, 0x64}, {SDL_SCANCODE_KP_5, 0x4c, 0x65}, {SDL_SCANCODE_KP_6, 0x4d, 0x66}, {SDL_SCANCODE_KP_PLUS, 0x4e, 0x6b},
    {SDL_SCANCODE_KP_1, 0x4f, 0x61}, {SDL_SCANCODE_KP_2, 0x50, 0x62}, {SDL_SCANCODE_KP_3, 0x51, 0x63}, {SDL_SCANCODE_KP_0, 0x52, 0x60}, {SDL_SCANCODE_KP_PERIOD, 0x53, 0x6e},
    {SDL_SCANCODE_NONUSBACKSLASH, 0x56, 0xe2}, {SDL_SCANCODE_F11, 0x57, 0x7a}, {SDL_SCANCODE_F12, 0x58, 0x7b}, {SDL_SCANCODE_KP_ENTER, 0x9c, 0x0d}, {SDL_SCANCODE_RCTRL, 0x9d, 0x11},
    {SDL_SCANCODE_KP_DIVIDE, 0xb5, 0x6f}, {SDL_SCANCODE_PRINTSCREEN, 0xb7, 0x2c}, {SDL_SCANCODE_RALT, 0xb8, 0x12}, {SDL_SCANCODE_PAUSE, 0xc5, 0x13}, {SDL_SCANCODE_HOME, 0xc7, 0x24},
    {SDL_SCANCODE_UP, 0xc8, 0x26}, {SDL_SCANCODE_PAGEUP, 0xc9, 0x21}, {SDL_SCANCODE_LEFT, 0xcb, 0x25}, {SDL_SCANCODE_RIGHT, 0xcd, 0x27}, {SDL_SCANCODE_END, 0xcf, 0x23},
    {SDL_SCANCODE_DOWN, 0xd0, 0x28}, {SDL_SCANCODE_PAGEDOWN, 0xd1, 0x22}, {SDL_SCANCODE_INSERT, 0xd2, 0x2d}, {SDL_SCANCODE_DELETE, 0xd3, 0x2e}, {SDL_SCANCODE_LGUI, 0xdb, 0x5b},
};
const Key *key_of(int sdl) { for (auto &k : keys) if (k.sdl == sdl) return &k; return nullptr; }

// ---- What DirectInput reports
struct Data { u32 offset, value, time, sequence; };
struct Device { bool mouse, acquired = false; u32 buffer = 0, event = 0; std::deque<Data> data; bool overflow = false; };
std::map<u32, Device> devices;          // by the address of the object
u8 key_state[256];
i32 axis[3]; u8 button_state[4];
u32 sequence;
void record(bool mouse, u32 offset, u32 value) {
    sequence++;
    for (auto &[a, d] : devices)
        if (d.mouse == mouse && d.acquired && d.buffer) {
            if (d.data.size() >= d.buffer) d.overflow = true; else d.data.push_back({offset, value, SDL_GetTicks(), sequence});
        }
}
u32 mouse_buttons() { return (button_state[0] ? 1 : 0) | (button_state[1] ? 2 : 0) | (button_state[2] ? 0x10 : 0); }
}

#ifdef _WIN32
VideoTurn::VideoTurn() {}
VideoTurn::~VideoTurn() {}
#else
VideoTurn::VideoTurn() { video.lock(); }        // always taken before `lock`
VideoTurn::~VideoTurn() { video.unlock(); }
#endif

SDL_Window *sdl_window() {
    std::lock_guard<std::recursive_mutex> g(lock);
    if (Window *w = find(main_window)) return w->sdl;
    for (auto &[h, w] : windows) if (w.sdl) return w.sdl;
    return nullptr;
}
Fit fit(SDL_Window *s, int width, int height) {
    std::lock_guard<std::recursive_mutex> g(lock);
    Fit f{0, 0, width, height, width, height, 1};
    for (auto &[h, w] : windows) if (w.sdl == s) { f.game_width = std::max(w.place.right - w.place.left, 1); f.game_height = std::max(w.place.bottom - w.place.top, 1); }
    f.scale = std::min(double(width) / f.game_width, double(height) / f.game_height);
    f.width = std::min(int(f.game_width * f.scale + 0.5), width); f.height = std::min(int(f.game_height * f.scale + 0.5), height);
    // A pixel missing at the side is rounding, not another shape
    if (width - f.width <= 2) f.width = width;
    if (height - f.height <= 2) f.height = height;
    f.x = (width - f.width) / 2; f.y = (height - f.height) / 2;
    return f;
}

SDL_Window *sdl_window_of(u32 h) { std::lock_guard<std::recursive_mutex> g(lock); Window *w = find(h); return w ? w->sdl : nullptr; }

static void mouse_at(i32 x, i32 y) {      // from the window to the picture of the game
    Window *w = find(main_window);
    if (!w) return;
    int width, height;
    SDL_GetWindowSize(w->sdl, &width, &height);
    Fit f = fit(w->sdl, width, height);
    const float zoom = menu_zoom;
    auto place = [&](i32 v, int size, int game) { return std::clamp(int(std::floor(((v + 0.5f) * game / std::max(size, 1) - game / 2.0f) / zoom + game / 2.0f)), 0, game - 1); };
    mouse_x = place(x - f.x, f.width, f.game_width); mouse_y = place(y - f.y, f.height, f.game_height);
}

// ---- What the user does, from the devices of the system or from a controller (pad.cpp)
void input_key(int scancode, bool down, bool repeat, bool alt) {
    std::lock_guard<std::recursive_mutex> g(lock);
    const Key *k = key_of(scancode);
    if (!k) return;
    if (!repeat) { key_state[k->dik] = down ? 0x80 : 0; record(false, k->dik, down ? 0x80 : 0); }
    u32 info = 1 | u32(k->dik & 0x7f) << 16 | (k->dik & 0x80 ? 1u << 24 : 0) | (repeat || !down ? 1u << 30 : 0) | (down ? 0 : 1u << 31);
    post(main_window, (alt ? 0x104 : 0x100) + !down, k->vk, info);
    if (down && (k->vk == 8 || k->vk == 9 || k->vk == 13 || k->vk == 27)) post(main_window, 0x102, k->vk, info);
}
// Puts the arrow of the system where the pointer of the game is. The events that come from this are not the player with the mouse
struct Moved { int x, y; bool stick; };
static std::vector<Moved> moved;
static void arrow_move(bool stick) {
    Window *w = find(main_window);
    if (!w || !w->sdl) return;
    int width, height;
    SDL_GetWindowSize(w->sdl, &width, &height);
    const Fit f = fit(w->sdl, width, height);
    const Moved to{f.x + int(((mouse_x + 0.5f - f.game_width / 2.0f) * menu_zoom + f.game_width / 2.0f) * f.width / f.game_width),
                   f.y + int(((mouse_y + 0.5f - f.game_height / 2.0f) * menu_zoom + f.game_height / 2.0f) * f.height / f.game_height), stick};
    if (moved.size() > 15) moved.erase(moved.begin());
    moved.push_back(to);
    SDL_WarpMouseInWindow(w->sdl, to.x, to.y);
}
static void arrow_show() {              // with a controller it stays hidden, until the stick or the mouse moves it
    const int show = cursor_count >= 0 && !pad_hides_arrow();
    if (SDL_ShowCursor(SDL_QUERY) != show) SDL_ShowCursor(show);
}
// Menus choose what is under the pointer, whatever the arrows did: with a controller it waits at the bottom, out of sight
static bool parked; static i32 parked_x, parked_y;
void input_park() {
    std::lock_guard<std::recursive_mutex> g(lock);
    Window *w = find(main_window);
    if (!w || parked) return;
    parked = true; parked_x = mouse_x; parked_y = mouse_y;
    mouse_x = (w->place.right - w->place.left) / 2; mouse_y = w->place.bottom - w->place.top - 1;     // at the sides it would turn the camera
    post(main_window, 0x200, mouse_buttons(), xy(mouse_x, mouse_y));
}
void input_motion(int x, int y, bool pointer) {
    std::lock_guard<std::recursive_mutex> g(lock);
    if (pointer && parked) { mouse_x = parked_x; mouse_y = parked_y; }
    parked = false;
    if (pointer) if (Window *w = find(main_window)) {      // from a controller: the arrow goes there too
        mouse_x = std::clamp(mouse_x + x, 0, std::max(w->place.right - w->place.left - 1, 0)); mouse_y = std::clamp(mouse_y + y, 0, std::max(w->place.bottom - w->place.top - 1, 0));
        arrow_move(true);
    }
    axis[0] += x; axis[1] += y;
    if (x) record(true, 0, u32(x));
    if (y) record(true, 4, u32(y));
    post(main_window, 0x200, mouse_buttons(), xy(mouse_x, mouse_y));
}
void input_button(int b, bool down) {
    std::lock_guard<std::recursive_mutex> g(lock);
    button_state[b] = down ? 0x80 : 0; record(true, 12 + u32(b), down ? 0x80 : 0);
    if (b < 3) post(main_window, (b == 0 ? 0x201 : b == 1 ? 0x204 : 0x207) + !down, mouse_buttons(), xy(mouse_x, mouse_y));
}
void input_wheel(int steps) {
    std::lock_guard<std::recursive_mutex> g(lock);
    axis[2] += steps * 120; record(true, 8, u32(steps * 120));
    post(main_window, 0x20a, u32(steps * 120) << 16 | mouse_buttons(), xy(mouse_x, mouse_y));
}

static bool is_movie(const Window &w) { return w.title == "SW Movie Player Window"; }
void input_poll() {
    VideoTurn turn;
    std::lock_guard<std::recursive_mutex> g(lock);
    SDL_Event e;
    while (SDL_PollEvent(&e)) switch (e.type) {
        case SDL_QUIT: post(main_window, 0x10); break;
        case SDL_WINDOWEVENT:
        {   // only a real change of the window in use: the game also opens and closes windows itself
            Window *w = find(main_window);
            if (e.window.event == SDL_WINDOWEVENT_MINIMIZED) note("window %u was minimized", e.window.windowID);
            if (!w || !w->shown || e.window.windowID != SDL_GetWindowID(w->sdl)) break;
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST && w->active && !focus_lost) focus_lost = SDL_GetTicks() | 1;
            if (e.window.event != SDL_WINDOWEVENT_FOCUS_GAINED) break;
            focus_lost = 0;
            if (!w->active && is_movie(*w)) { w->active = true; note("in front again"); movies_hold(false); break; }
            if (!w->active) { w->active = true; note("in front again"); post(main_window, 0x1c, 1); post(main_window, 0x06, 1); post(main_window, 0x07); }
            break;
        }
        case SDL_KEYDOWN: case SDL_KEYUP: {
            pad_put_down();
            input_key(e.key.keysym.scancode, e.type == SDL_KEYDOWN, e.key.repeat, e.key.keysym.mod & KMOD_ALT);
            break;
        }
        case SDL_TEXTINPUT:
            for (const u8 *c = reinterpret_cast<u8 *>(e.text.text); *c; c++) {
                if (*c < 0x80) post(main_window, 0x102, *c, 1);
                else if ((*c & 0xe0) == 0xc0 && c[1]) { if (const u8 letter = game_byte(u32(*c & 0x1f) << 6 | (c[1] & 0x3f))) post(main_window, 0x102, letter, 1); c++; }
            }
            break;
        case SDL_MOUSEMOTION:
        {
            const auto ours = std::find_if(moved.begin(), moved.end(), [&](const Moved &m) { return m.x == e.motion.x && m.y == e.motion.y; });
            const bool by_game = ours != moved.end(), by_stick = by_game && ours->stick;
            if (by_game) moved.erase(moved.begin(), ours + 1);
            if (by_stick) break;
            mouse_at(e.motion.x, e.motion.y);
            if (!by_game && std::abs(e.motion.xrel) + std::abs(e.motion.yrel) > 6) pad_put_down();
            input_motion(e.motion.xrel, e.motion.yrel, false);
            break;
        }
        case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP: {
            pad_put_down();
            int b = e.button.button == SDL_BUTTON_LEFT ? 0 : e.button.button == SDL_BUTTON_RIGHT ? 1 : e.button.button == SDL_BUTTON_MIDDLE ? 2 : 3;
            mouse_at(e.button.x, e.button.y);
            input_button(b, e.type == SDL_MOUSEBUTTONDOWN);
            break;
        }
        case SDL_MOUSEWHEEL:
            input_wheel(e.wheel.y);
            break;
    }
    { Window *w = find(main_window); curtain_poll(w && w->shown ? w->sdl : nullptr); }
    { Window *w = find(main_window); pad_poll(w && w->active); }
    arrow_show();
    // Another program is in front, not another window of ours. The original then leaves a movie half way, still at the size of the movies, and
    // starts it again on return; that ended in a wrong picture or a crash. Here a movie waits instead, and the game does not know.
    if (focus_lost && SDL_GetTicks() - focus_lost > 250) {
        focus_lost = 0;
        Window *w = find(main_window);
        if (w && w->active && !SDL_GetKeyboardFocus()) {
            w->active = false; note("another program is in front");
            for (int i = 0; i < 256; i++) if (key_state[i]) { key_state[i] = 0; record(false, u32(i), 0); }
            if (is_movie(*w)) movies_hold(true);
            else { post(main_window, 0x08); post(main_window, 0x06, 0); post(main_window, 0x1c, 0); }
        }
    }
}

// ---- Windows
u32 window_kind = SDL_WINDOW_OPENGL;
void (*window_swap)(SDL_Window *) = SDL_GL_SwapWindow;
void (*window_closing)(SDL_Window *) = nullptr;
static u32 win_RegisterClassA(const u32 *c) { classes[at<char>(c[9])] = c[1]; return 0xc000 + u32(classes.size()); }
static void show(SDL_Window *s) {
    { std::lock_guard<std::recursive_mutex> g(lock); for (auto &[h, w] : windows) if (w.shown && w.sdl != s) { curtain_close(w.sdl); break; } }
    SDL_ShowWindow(s);
    curtain_front(s);
}
static u32 win_CreateWindowExA(u32 ex, const char *cls, const char *title, u32 style, i32 x, i32 y, i32 w, i32 h, u32 parent, u32 menu, u32 instance, u32 parameter) {
    selftest();
    if (!classes.count(cls)) { note("no window class %s", cls); return 0; }
    if (!SDL_WasInit(SDL_INIT_VIDEO) && SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) stop("SDL: %s", SDL_GetError());
    pad_start();
    if (w == i32(0x80000000)) w = 640;
    if (h == i32(0x80000000)) h = 480;
    if (x == i32(0x80000000)) x = y = 0;
    note("window %s: %dx%d, style %x", title ? title : "", w, h, style);
    Window n;
    {
        VideoTurn turn;
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24); SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
        int left = SDL_WINDOWPOS_CENTERED, top = SDL_WINDOWPOS_CENTERED, width = display().window_width, height = display().window_height;
        u32 kind = window_kind | SDL_WINDOW_HIDDEN | (display().full ? u32(SDL_WINDOW_FULLSCREEN_DESKTOP) : 0);
#ifdef _WIN32
        // A window without borders, as large as the screen. SDL minimizes its "full screen" windows when another one opens, which is
        // what the game does around each movie: Windows may then bring another program to the front.
        if (SDL_Rect r; display().full && !SDL_GetDisplayBounds(0, &r)) { left = r.x; top = r.y; width = r.w; height = r.h; kind = window_kind | SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS; }
#endif
        n.sdl = SDL_CreateWindow(title ? title : "", left, top, width, height, kind);
    }
    if (!n.sdl) stop("cannot open a window: %s", SDL_GetError());
    n.thread = guest->id; n.procedure = classes[cls]; n.style = style; n.ex_style = ex; n.place = {x, y, x + w, y + h}; n.title = title ? title : "";
    u32 id;
    {
        std::lock_guard<std::recursive_mutex> g(lock);
        id = next_window += 4;
        windows[id] = n;
        main_window = id;               // the last one is the one for the game
    }
    u32 create = guest_alloc(48);
    u32 v[12] = {parameter, instance, menu, parent, u32(h), u32(w), u32(y), u32(x), style, low(title), low(cls), ex};
    std::memcpy(at(create), v, sizeof v);
    send(id, 0x81, 0, create);
    u32 bad = send(id, 0x01, 0, create);
    guest_free(create);
    if (bad == 0xffffffff) return 0;
    if (style & 0x10000000) { { VideoTurn turn; show(n.sdl); } Window *p = find(id); p->shown = p->active = true; send(id, 0x1c, 1, 0); send(id, 0x06, 1, 0); send(id, 0x07, 0, 0); }
    return id;
}
static u32 win_DestroyWindow(u32 h) {
    Window *w = find(h);
    if (!w) return 0;
    send(h, 0x02, 0, 0);
    VideoTurn turn;
    std::lock_guard<std::recursive_mutex> g(lock);
    if (window_closing) window_closing(w->sdl);
    curtain_close(w->sdl);
    SDL_DestroyWindow(w->sdl);
    windows.erase(h);
    queue.erase(std::remove_if(queue.begin(), queue.end(), [&](const Queued &q) { return q.m.window == h; }), queue.end());
    if (main_window == h) main_window = windows.empty() ? 0 : windows.rbegin()->first;
    return 1;
}
static u32 win_DefWindowProcA(u32 h, u32 m, u32, u32) {
    if (m == 0x10) win_DestroyWindow(h);
    return m == 0x81 ? 1 : 0;
}
static u32 win_ShowWindow(u32 h, i32 how) {
    Window *w = find(h);
    if (!w) return 0;
    bool was = w->shown;
    w->shown = how != 0;
    { VideoTurn turn; if (how && !was) show(w->sdl); else if (how) SDL_ShowWindow(w->sdl); else SDL_HideWindow(w->sdl); }
    if (how && !was) { w->active = true; send(h, 0x1c, 1, 0); send(h, 0x06, 1, 0); send(h, 0x07, 0, 0); }
    return was;
}
static void resize(u32 h, i32 x, i32 y, i32 cx, i32 cy, bool move, bool size) {
    Window *w = find(h);
    if (!w) return;
    if (move) { cx += 0; w->place = {x, y, x + w->place.right - w->place.left, y + w->place.bottom - w->place.top}; }
    if (size && cx > 0 && cy > 0) {
        w->place.right = w->place.left + cx; w->place.bottom = w->place.top + cy;
        send(h, 0x05, 0, xy(cx, cy));
    }
}
static u32 win_SetWindowPos(u32 h, u32, i32 x, i32 y, i32 cx, i32 cy, u32 flags) {
    resize(h, x, y, cx, cy, !(flags & 2), !(flags & 1));
    if (flags & 0x40) win_ShowWindow(h, 5);
    if (flags & 0x80) win_ShowWindow(h, 0);
    return 1;
}
static u32 win_MoveWindow(u32 h, i32 x, i32 y, i32 cx, i32 cy, u32) { resize(h, x, y, cx, cy, true, true); return 1; }
static u32 win_SetWindowTextA(u32 h, const char *t) { Window *w = find(h); if (!w) return 0; w->title = t; VideoTurn turn; SDL_SetWindowTitle(w->sdl, t); return 1; }
static u32 win_SetWindowLongA(u32 h, i32 index, u32 value) {
    Window *w = find(h);
    if (!w) return 0;
    u32 &v = index == -4 ? w->procedure : index == -16 ? w->style : index == -20 ? w->ex_style : w->user;
    std::swap(v, value);
    return value;
}
static u32 win_GetWindowRect(u32 h, Rect *r) {
    if (Window *w = find(h)) { *r = w->place; return 1; }
    SDL_DisplayMode m{}; SDL_GetDesktopDisplayMode(0, &m);
    *r = {0, 0, mode_width ? mode_width : m.w, mode_height ? mode_height : m.h};
    return 1;
}
static u32 win_GetWindowInfo(u32 h, u32 *i) {
    Window *w = find(h);
    if (!w) return 0;
    std::memcpy(i + 1, &w->place, 16); std::memcpy(i + 5, &w->place, 16);
    i[9] = w->style; i[10] = w->ex_style; i[11] = 1; i[12] = i[13] = 0; i[14] = 0x5000000;
    return 1;
}
static u32 win_ClientToScreen(u32 h, Point *p) { if (Window *w = find(h)) { p->x += w->place.left; p->y += w->place.top; } return 1; }
static u32 win_ScreenToClient(u32 h, Point *p) { if (Window *w = find(h)) { p->x -= w->place.left; p->y -= w->place.top; } return 1; }
static u32 win_AdjustWindowRect(Rect *, u32, u32) { return 1; }     // windows have no border as the program sees them
static u32 win_FindWindowA(const char *, const char *) { return 0; }
static u32 win_GetDesktopWindow() { return 0x10010; }
static u32 win_EnableWindow(u32, u32) { return 0; }
static u32 win_SetCapture(u32) { return 0; }

// ---- Messages
static u32 fetch(Message *m, u32 first, u32 last, u32 flags) {
    input_poll();
    std::lock_guard<std::recursive_mutex> g(lock);
    for (auto i = queue.begin(); i != queue.end(); ++i)
        if (i->thread == guest->id && ((!first && !last) || (i->m.message >= first && i->m.message <= last) || i->m.message == 0x12)) { *m = i->m; if (flags & 1) queue.erase(i); return 1; }
    return 0;
}
static u32 win_PeekMessageA(Message *m, u32, u32 first, u32 last, u32 flags) { return fetch(m, first, last, flags); }
static u32 win_GetMessageA(Message *m, u32, u32 first, u32 last) { while (!fetch(m, first, last, 1)) SDL_Delay(1); return m->message != 0x12; }
static u32 win_DispatchMessageA(const Message *m) { return m->window ? send(m->window, m->message, m->wparam, m->lparam) : 0; }
static u32 win_TranslateMessage(const Message *) { return 1; }      // the characters come from SDL
static u32 win_SendMessageA(u32 h, u32 m, u32 w, u32 l) { return send(h, m, w, l); }
static u32 win_PostMessageA(u32 h, u32 m, u32 w, u32 l) { post(h, m, w, l); return 1; }
static void win_PostQuitMessage(u32 code) { post(0, 0x12, code); }
static u32 win_MessageBoxA(u32, const char *text, const char *title, u32 type) {
    fprintf(stderr, "kotor: %s: %s\n", title ? title : "", text ? text : "");
    { VideoTurn turn; curtain_drop(); }
    if (!getenv("KOTOR_QUIET")) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, title ? title : "", text ? text : "", nullptr);
    return (type & 15) == 4 || (type & 15) == 3 ? 6 : 1;
}

// ---- Screen, cursor
static u32 win_MonitorFromWindow(u32, u32) { return 0x20001; }
static u32 win_GetMonitorInfoA(u32, u32 *i) { Rect r; win_GetWindowRect(0, &r); std::memcpy(i + 1, &r, 16); std::memcpy(i + 5, &r, 16); i[9] = 1; return 1; }
// One size for the movies, and then the sizes to choose from in the options: the same size for the game, see display.cpp
static u32 win_EnumDisplaySettingsA(const char *, u32 index, u8 *m) {   // DEVMODEA: 156 bytes
    if (!SDL_WasInit(SDL_INIT_VIDEO)) SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
    const auto &sizes = offered_sizes();
    SDL_Point p{display().game_width, display().game_height};
    u32 frequency = 60;
    if (index >= 0xfffffffe) { SDL_DisplayMode d{}; SDL_GetDesktopDisplayMode(0, &d); p = {mode_width ? mode_width : d.w, mode_height ? mode_height : d.h}; }
    else if (!index) p = {640, 480};
    else if (index <= sizes.size()) {
        frequency += index - 1;
        // The options ask for a size and at once write it with the format "%d x %d @ %d Hz", at this address: show the real one
        snprintf(at<char>(0x758308), 16, "%d x %d", sizes[index - 1].width, sizes[index - 1].height);
    } else return 0;
    u32 v[5] = {32, u32(p.x), u32(p.y), 0, frequency}, fields = 0x5c0000;
    std::memcpy(m + 40, &fields, 4); std::memcpy(m + 104, v, 20);
    return 1;
}
static u32 win_ChangeDisplaySettingsA(const u8 *m, u32) {
    if (!m) { mode_width = mode_height = 0; return 0; }
    u32 v[5]; std::memcpy(v, m + 104, 20);
    mode_width = i32(v[1]); mode_height = i32(v[2]);
    note("display mode %dx%d, %u", mode_width, mode_height, v[4]);
    if (mode_width == display().game_width && mode_height == display().game_height && v[4] >= 60) {
        offered_size_choose(v[4] - 60);
        if (!display().full) if (SDL_Window *w = sdl_window()) {
            const PictureSize &s = picture_sizes()[picture_size()];
            VideoTurn turn;
            SDL_SetWindowSize(w, s.width, s.height);
        }
    }
    return 0;
}
static u32 win_SystemParametersInfoA(u32 what, u32, u32 *p, u32) { if (what == 0x10 && p) *p = 0; return 1; }
static u32 win_ShowCursor(u32 show) { VideoTurn turn; cursor_count += show ? 1 : -1; if (!show) pad_arrow_gone(); arrow_show(); return u32(cursor_count); }
static u32 win_SetCursor(u32 c) { std::swap(c, cursor); return c; }
static u32 win_LoadCursorA(u32, u32) { return 0x10003; }
static u32 win_LoadIconA(u32, u32) { return 0x10005; }
static u32 win_DestroyCursor(u32) { return 1; }
static u32 win_SetCursorPos(i32 x, i32 y) {
    VideoTurn turn;
    std::lock_guard<std::recursive_mutex> g(lock);
    if (Window *w = find(main_window)) { mouse_x = x - w->place.left; mouse_y = y - w->place.top; arrow_move(false); }
    return 1;
}
static u32 win_GetCursorInfo(u32 *i) {
    Point p{mouse_x, mouse_y}; win_ClientToScreen(main_window, &p);
    i[1] = cursor_count >= 0; i[2] = cursor; i[3] = u32(p.x); i[4] = u32(p.y);
    return 1;
}

// ---- gdi32: a device context is the number of its window plus one
static u32 win_GetDC(u32 h) { return (h ? h : main_window) + 1; }
static u32 win_ReleaseDC(u32, u32) { return 1; }
static u32 win_GetStockObject(i32 n) { return 0x30000 + u32(n); }
static u32 win_PatBlt(u32, i32, i32, i32, i32, u32) { return 1; }
static u32 win_ChoosePixelFormat(u32, const u8 *) { return 1; }
static u32 win_SetPixelFormat(u32 dc, i32 format, const u8 *) {
    std::lock_guard<std::recursive_mutex> l(lock);
    auto w = windows.find(dc - 1);
    if (w != windows.end()) w->second.format = std::clamp(format, 1, 4);
    return 1;
}
u32 window_samples(SDL_Window *s) {
    std::lock_guard<std::recursive_mutex> l(lock);
    for (auto &w : windows) if (w.second.sdl == s) return 1u << (w.second.format - 1);
    return 1;
}
static u32 win_DescribePixelFormat(u32, i32, u32 size, u8 *p) {
    static const u8 format[40] = {40, 0, 1, 0, 0x25, 0, 0, 0, 0, 32, 8, 16, 8, 8, 8, 0, 8, 24, 0, 0, 0, 0, 0, 24, 8, 0, 0};
    if (p) std::memcpy(p, format, std::min(size, 40u));
    return 1;
}
static u32 win_SwapBuffers(u32 dc) {
    if (logging) {
        static u32 frames, from, before;
        const u32 now = SDL_GetTicks();
        if (before && now - before >= 500) note("a wait of %u ms", now - before);      // loading, or a jerk
        before = now;
        if (u32 t = now; ++frames, t - from >= 10000) { if (from) note("%.1f frames a second", frames * 1000.0 / (t - from)); frames = 0; from = t; }
    }
    if (Window *w = find(dc - 1)) { window_swap(w->sdl); if (w->shown) { VideoTurn turn; curtain_open(w->sdl); } }
    return 1;
}
static u32 win_SetDeviceGammaRamp(u32, const u16 *ramp) { VideoTurn turn; Window *w = find(main_window); if (w) SDL_SetWindowGammaRamp(w->sdl, ramp, ramp + 256, ramp + 512); return 1; }

static u32 win_ImmGetContext(u32) { return 0; }
static u32 win_ImmReleaseContext(u32, u32) { return 1; }
static u32 win_ImmGetOpenStatus(u32) { return 0; }
static u32 win_ImmGetCandidateListA(u32, u32, u32, u32) { return 0; }
static u32 win_ImmGetCompositionStringA(u32, u32, u32, u32) { return 0; }

// ---- DirectInput 8. The objects and their method tables live in the program's memory.
template <size_t N> static u32 method_table(const char *what, const Handler (&list)[N]) {
    u32 t = guest_alloc(4 * N);
    for (u32 i = 0; i < N; i++) { std::string n = std::string(what) + " method " + std::to_string(i); at<u32>(t)[i] = import_dynamic(n.c_str(), list[i]); }
    return t;
}
constexpr u32 BAD = 0x80004001;
template <class... A> static u32 di_no(A...) { return BAD; }
template <class... A> static u32 di_yes(A...) { return 0; }
static u32 di_query(u32 self, u32, u32 *out) { *out = self; return 0; }
static u32 di_ref(u32) { return 1; }
static u32 di_release(u32 self) { std::lock_guard<std::recursive_mutex> g(lock); devices.erase(self); return 0; }

static u32 dev_caps(u32 self, u32 *c) { bool m = devices[self].mouse; c[1] = 1; c[2] = m ? 0x112 : 0x413; c[3] = m ? 3 : 0; c[4] = m ? 4 : 128; c[5] = 0; return 0; }
static u32 dev_set_property(u32 self, u32 property, const u32 *header) { if (property == 1) devices[self].buffer = header[4]; return 0; }
#ifdef _WIN32
extern "C" __declspec(dllimport) int __stdcall GetKeyNameTextA(long, char *, int);
#endif
// The game shows the names of the keys, in the language of the system
static bool key_name(u32 dik, char *name, size_t size) {
    const Key *key = nullptr;
    for (auto &k : keys) if (k.dik == dik) key = &k;
    if (!key) return false;
    *name = 0;
#ifdef _WIN32
    const bool extended = dik == 0x45 || (dik > 0x80 && dik != 0xc5);
    GetKeyNameTextA(long((dik & 0x7f) << 16 | (extended ? 1u << 24 : 0u)), name, int(size));
#endif
    if (!*name) {
        const char *n = SDL_GetKeyName(SDL_GetKeyFromScancode(SDL_Scancode(key->sdl)));
        if (!*n || *n & 0x80) n = SDL_GetScancodeName(SDL_Scancode(key->sdl));
        snprintf(name, size, "%s", n);
    }
    return true;
}
static u32 dev_object_info(u32 self, u32 *i, u32 object, u32 how) {
    const u32 dik = how == 2 ? object >> 8 & 0xffff : object, size = i[0];
    char name[260];
    if (devices[self].mouse) return BAD;
    if (!key_name(dik, name, sizeof name)) return 0x80070002;
    std::memset(i + 1, 0, size - 4);
    i[1] = 0x55728220; i[2] = 0x11cfd33c; i[3] = 0x4544c7bf; i[4] = 0x00005453;       // GUID_Key
    i[5] = dik; i[6] = dik << 8 | 4;
    std::memcpy(i + 8, name, sizeof name);
    return 0;
}
static u32 dev_get_property(u32 self, u32 property, u32 *header) {
    if (property == 20) {       // DIPROP_KEYNAME, in 16 bits
        char name[260];
        if (devices[self].mouse || !key_name(header[2], name, sizeof name)) return 0x80070002;
        u16 *out = reinterpret_cast<u16 *>(header + 4);
        int i = 0;
        for (; name[i] && i < 259; i++) out[i] = u8(name[i]);
        out[i] = 0;
        return 0;
    }
    header[4] = property == 1 ? devices[self].buffer : 0;
    return 0;
}
static u32 dev_acquire(u32 self) { std::lock_guard<std::recursive_mutex> g(lock); auto &d = devices[self]; bool was = d.acquired; d.acquired = true; return was; }
static u32 dev_unacquire(u32 self) { std::lock_guard<std::recursive_mutex> g(lock); auto &d = devices[self]; d.acquired = false; d.data.clear(); return 0; }
static u32 dev_state(u32 self, u32 size, u8 *out) {
    std::lock_guard<std::recursive_mutex> g(lock);
    auto &d = devices[self];
    if (!d.acquired) return 0x8007000c;
    std::memset(out, 0, size);
    if (d.mouse) {
        std::memcpy(out, axis, std::min(size, 12u)); if (size >= 16) std::memcpy(out + 12, button_state, 4);
        std::memset(axis, 0, sizeof axis);
    } else std::memcpy(out, key_state, std::min(size, 256u));
    return 0;
}
static u32 dev_data(u32 self, u32 size, u32 *out, u32 *count, u32 flags) {
    std::lock_guard<std::recursive_mutex> g(lock);
    auto &d = devices[self];
    if (!d.acquired) return 0x8007000c;
    if (!d.buffer) return 0x80040207;
    u32 n = std::min(*count, u32(d.data.size()));
    if (out) for (u32 i = 0; i < n; i++) { std::memcpy(reinterpret_cast<u8 *>(out) + i * size, &d.data[i], 16); if (size >= 20) std::memset(reinterpret_cast<u8 *>(out) + i * size + 16, 0, 4); }
    if (!(flags & 1)) d.data.erase(d.data.begin(), d.data.begin() + n);
    *count = n;
    bool lost = d.overflow; d.overflow = false;
    return lost ? 1 : 0;
}
static u32 dev_info(u32 self, u32 *i) { u32 size = i[0]; std::memset(i + 1, 0, size - 4); i[9] = devices[self].mouse ? 0x112 : 0x413; std::strcpy(reinterpret_cast<char *>(i + 10), devices[self].mouse ? "Mouse" : "Keyboard"); return 0; }

static u32 make_device(bool mouse) {
    static const Handler methods[] = {
        stdcall<di_query>, stdcall<di_ref>, stdcall<di_release>, stdcall<dev_caps>, stdcall<di_yes<u32, u32, u32, u32>> /* EnumObjects */,
        stdcall<dev_get_property>, stdcall<dev_set_property>, stdcall<dev_acquire>, stdcall<dev_unacquire>, stdcall<dev_state>, stdcall<dev_data>,
        stdcall<di_yes<u32, u32>> /* SetDataFormat */, stdcall<di_yes<u32, u32>> /* SetEventNotification */, stdcall<di_yes<u32, u32, u32>> /* SetCooperativeLevel */,
        stdcall<dev_object_info>, stdcall<dev_info>, stdcall<di_yes<u32, u32, u32>> /* RunControlPanel */, stdcall<di_yes<u32, u32, u32, u32>> /* Initialize */,
        stdcall<di_no<u32, u32, u32, u32, u32>> /* CreateEffect */, stdcall<di_yes<u32, u32, u32, u32>> /* EnumEffects */, stdcall<di_no<u32, u32, u32>> /* GetEffectInfo */,
        stdcall<di_no<u32, u32>> /* GetForceFeedbackState */, stdcall<di_no<u32, u32>> /* SendForceFeedbackCommand */, stdcall<di_yes<u32, u32, u32, u32>> /* EnumCreatedEffectObjects */,
        stdcall<di_no<u32, u32>> /* Escape */, stdcall<di_yes<u32>> /* Poll */, stdcall<di_no<u32, u32, u32, u32, u32>> /* SendDeviceData */,
        stdcall<di_no<u32, u32, u32, u32, u32>> /* EnumEffectsInFile */, stdcall<di_no<u32, u32, u32, u32, u32>> /* WriteEffectToFile */,
        stdcall<di_no<u32, u32, u32, u32>> /* BuildActionMap */, stdcall<di_no<u32, u32, u32, u32>> /* SetActionMap */, stdcall<di_no<u32, u32>> /* GetImageInfo */};
    static u32 table = method_table("IDirectInputDevice8", methods);
    u32 o = guest_alloc(16);
    *at<u32>(o) = table;
    std::lock_guard<std::recursive_mutex> g(lock);
    devices[o].mouse = mouse;
    return o;
}
static u32 di_create(u32, const u32 *id, u32 *out, u32) {
    // the identifiers of the system keyboard and mouse differ in the first number
    if (id[0] == 0x6f1d2b60) *out = make_device(true);
    else if (id[0] == 0x6f1d2b61) *out = make_device(false);
    else { *out = 0; return 0x80040154; }
    return 0;
}
static u32 win_DirectInput8Create(u32, u32, u32, u32 *out, u32) {
    static const Handler methods[] = {
        stdcall<di_query>, stdcall<di_ref>, stdcall<di_release>, stdcall<di_create>, stdcall<di_yes<u32, u32, u32, u32, u32>> /* EnumDevices: no controllers yet */,
        stdcall<di_no<u32, u32>> /* GetDeviceStatus */, stdcall<di_yes<u32, u32, u32>> /* RunControlPanel */, stdcall<di_yes<u32, u32, u32>> /* Initialize */,
        stdcall<di_no<u32, u32, u32, u32>> /* FindDevice */, stdcall<di_no<u32, u32, u32, u32, u32, u32>> /* EnumDevicesBySemantics */, stdcall<di_no<u32, u32, u32, u32, u32>> /* ConfigureDevices */};
    static u32 table = method_table("IDirectInput8", methods);
    u32 o = guest_alloc(16);
    *at<u32>(o) = table; *out = o;
    return 0;
}

static const Import list[] = {
    IMPORT(RegisterClassA), IMPORT(CreateWindowExA), IMPORT(DestroyWindow), IMPORT(DefWindowProcA), IMPORT(ShowWindow), IMPORT(SetWindowPos), IMPORT(MoveWindow),
    IMPORT(SetWindowTextA), IMPORT(SetWindowLongA), IMPORT(GetWindowRect), IMPORT(GetWindowInfo), IMPORT(ClientToScreen), IMPORT(ScreenToClient), IMPORT(AdjustWindowRect),
    IMPORT(FindWindowA), IMPORT(GetDesktopWindow), IMPORT(EnableWindow), IMPORT(SetCapture), IMPORT(PeekMessageA), IMPORT(GetMessageA), IMPORT(DispatchMessageA),
    IMPORT(TranslateMessage), IMPORT(SendMessageA), IMPORT(PostMessageA), IMPORT(PostQuitMessage), IMPORT(MessageBoxA), IMPORT(MonitorFromWindow), IMPORT(GetMonitorInfoA),
    IMPORT(EnumDisplaySettingsA), IMPORT(ChangeDisplaySettingsA), IMPORT(SystemParametersInfoA), IMPORT(ShowCursor), IMPORT(SetCursor), IMPORT(LoadCursorA), IMPORT(LoadIconA),
    IMPORT(DestroyCursor), IMPORT(SetCursorPos), IMPORT(GetCursorInfo), IMPORT(GetDC), IMPORT(ReleaseDC), IMPORT(GetStockObject), IMPORT(PatBlt), IMPORT(ChoosePixelFormat),
    IMPORT(SetPixelFormat), IMPORT(DescribePixelFormat), IMPORT(SwapBuffers), IMPORT(SetDeviceGammaRamp), IMPORT(ImmGetContext), IMPORT(ImmReleaseContext), IMPORT(ImmGetOpenStatus),
    IMPORT(ImmGetCandidateListA), IMPORT(ImmGetCompositionStringA), IMPORT(DirectInput8Create),
};
static Table table(list, std::size(list));
