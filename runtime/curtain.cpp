// The game closes its window and opens another one before and after each movie. In between, the desktop would be seen,
// and Windows gives the front to another program, which the game may then not get back: it stays behind.
// SDL also minimizes a window that fills the screen when a second one does: on Windows ours are not of that kind, see window.cpp.
// The original has a black window of its own for this, "Knights Cinematic Backdrop", but asks for it with the wrong class and never gets it.
#include "curtain.hpp"
#include "guest.hpp"
#include <SDL.h>
#include <atomic>

constexpr u32 LONGEST = 10000;              // whatever happens, it does not cover the screen for longer
// The system takes a moment to put a new window in its place: until then the curtain stays
static std::atomic<u32> first_picture;      // when; 0: not yet
static bool in_place() {
    if (!first_picture) first_picture = SDL_GetTicks() | 1;
    return SDL_GetTicks() - first_picture > 300;
}

#ifdef _WIN32
// A window belongs to the thread that made it and goes away with it, and the one of the first movies ends with them: the curtain has its own thread.
#include <SDL_syswm.h>
#include <windows.h>
static std::atomic<HWND> curtain;
static std::atomic<bool> up;
static std::atomic<u32> changed;            // when a new window took the place of one that was in front; 0: nothing to look after
constexpr UINT RAISE = WM_APP + 1, LOWER = WM_APP + 2;

static bool ours_in_front() { DWORD process = 0; GetWindowThreadProcessId(GetForegroundWindow(), &process); return process == GetCurrentProcessId(); }
static LRESULT CALLBACK procedure(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case RAISE: {
            const RECT &r = *reinterpret_cast<const RECT *>(l);
            SetWindowPos(h, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_SHOWWINDOW);
            UpdateWindow(h); SetForegroundWindow(h); SetTimer(h, 1, LONGEST, nullptr);
            return 0;
        }
        case LOWER: case WM_TIMER: 
            KillTimer(h, 1); up = false;
            // ShowWindow would give the front to whoever is next
            SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
            return 0;
        case WM_SETCURSOR: SetCursor(nullptr); return 1;
        case WM_CLOSE: return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
static DWORD WINAPI run(void *ready) {
    WNDCLASSA c{};
    c.lpfnWndProc = procedure; c.hInstance = GetModuleHandleA(nullptr); c.hbrBackground = HBRUSH(GetStockObject(BLACK_BRUSH)); c.lpszClassName = "KOTOR Reforged curtain";
    RegisterClassA(&c);
    curtain = CreateWindowExA(WS_EX_TOOLWINDOW, c.lpszClassName, "KOTOR Reforged", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, c.hInstance, nullptr);
    if (!curtain) note("no window to cover the desktop: error %lu", GetLastError());
    SetEvent(HANDLE(ready));
    for (MSG m; curtain && GetMessageA(&m, nullptr, 0, 0) > 0;) DispatchMessageA(&m);
    return 0;
}
static bool start() {
    HANDLE ready = CreateEventA(nullptr, TRUE, FALSE, nullptr), thread = CreateThread(nullptr, 0, run, ready, 0, nullptr);
    if (thread) { WaitForSingleObject(ready, INFINITE); CloseHandle(thread); }
    CloseHandle(ready);
    return thread && curtain;
}
void curtain_close(SDL_Window *w) {
    SDL_SysWMinfo i; SDL_VERSION(&i.version);
    if (up || !(SDL_GetWindowFlags(w) & SDL_WINDOW_SHOWN) || !SDL_GetWindowWMInfo(w, &i)) return;
    const HWND h = i.info.win.window;
    RECT r;
    if (!ours_in_front() || IsIconic(h) || !GetWindowRect(h, &r)) return;       // not over another program that the player went to
    static const bool started = start();
    if (started) { first_picture = 0; up = true; SendMessageA(curtain, RAISE, 0, LPARAM(&r)); }
}
void curtain_front(SDL_Window *w) {
    if (!up) return;
    changed = SDL_GetTicks() | 1;
    if (ours_in_front()) { first_picture = 0; SDL_RaiseWindow(w); }
}
void curtain_open(SDL_Window *w) {
    if (!up) return;
    if (GetForegroundWindow() == curtain) SDL_RaiseWindow(w);       // or the front would go to another program
    if (in_place()) curtain_drop();
}
void curtain_drop() { if (up) SendMessageA(curtain, LOWER, 0, 0); }
// The system or a program may still have put the game behind or minimized it, or given the keys to another window of ours: then it comes back,
// again and again for a moment after each change of window. Not if the player is going to another program.
void curtain_poll(SDL_Window *w) {
    static u32 tried; static int tries;
    if (!changed || !w) return;
    const u32 now = SDL_GetTicks(), passed = now - changed;
    if (passed > 3000 || GetAsyncKeyState(VK_MENU) < 0 || GetAsyncKeyState(VK_LWIN) < 0 || GetAsyncKeyState(VK_RWIN) < 0) { changed = 0; return; }
    if (passed < 200) { tries = 0; return; }
    if (tries && now - tried < 250) return;
    SDL_SysWMinfo i; SDL_VERSION(&i.version);
    if (!SDL_GetWindowWMInfo(w, &i)) return;
    const HWND h = i.info.win.window, front = GetForegroundWindow();
    if (GetWindowThreadProcessId(h, nullptr) != GetCurrentThreadId()) return;
    const bool small = IsIconic(h);
    if (!small && (front == h || (up && front == curtain))) { if (front == h && SDL_GetKeyboardFocus() != w) SetFocus(h); return; }
    tried = now;
    char name[64] = "nothing";
    if (front) GetClassNameA(front, name, sizeof name);
    if (!tries++) note("after a change of window the game was %s, with \"%s\" in front: it comes back", small ? "minimized" : "behind", name);
    if (small) ShowWindow(h, SW_RESTORE);
    // Windows gives the front only to who has it, shares its input, or had the last input: this one does nothing
    INPUT none{}; none.type = INPUT_MOUSE;
    SendInput(1, &none, sizeof none);
    const DWORD other = front && !ours_in_front() && !IsHungAppWindow(front) ? GetWindowThreadProcessId(front, nullptr) : 0;
    const bool shared = other && AttachThreadInput(GetCurrentThreadId(), other, TRUE);
    for (HWND place : {HWND_TOPMOST, HWND_NOTOPMOST}) SetWindowPos(h, place, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);      // above the others even without the front
    SetForegroundWindow(h);
    if (shared) AttachThreadInput(GetCurrentThreadId(), other, FALSE);
}
#else
// Here it is a window that the window manager does not handle, above the others
#include <SDL_syswm.h>
#include <dlfcn.h>
static SDL_Window *curtain;
static u32 since, changed, tried;           // changed: when a new window took the place of one with the keys; 0: it has them
// When a window closes, the manager gives the keys to another program. KWin then refuses them to our new window, for not taking them from who
// has them: the panel of KDE stays above the game, which does not hear the controller. It obeys who asks as a pager or a task bar does.
static void ask_for_front(SDL_Window *w) {
#ifdef SDL_VIDEO_DRIVER_X11
    SDL_SysWMinfo i; SDL_VERSION(&i.version);
    if (!SDL_GetWindowWMInfo(w, &i) || i.subsystem != SDL_SYSWM_X11) return;
    static void *const x11 = dlopen("libX11.so.6", RTLD_LAZY);
    if (!x11) return;
    static const auto atom = reinterpret_cast<decltype(&XInternAtom)>(dlsym(x11, "XInternAtom"));
    static const auto send = reinterpret_cast<decltype(&XSendEvent)>(dlsym(x11, "XSendEvent"));
    static const auto root = reinterpret_cast<decltype(&XDefaultRootWindow)>(dlsym(x11, "XDefaultRootWindow"));
    static const auto flush = reinterpret_cast<decltype(&XFlush)>(dlsym(x11, "XFlush"));
    if (!atom || !send || !root || !flush) return;
    Display *const d = i.info.x11.display;
    XEvent e{};
    e.xclient.type = ClientMessage; e.xclient.window = i.info.x11.window; e.xclient.message_type = atom(d, "_NET_ACTIVE_WINDOW", False);
    e.xclient.format = 32; e.xclient.data.l[0] = 2;
    send(d, root(d), False, SubstructureNotifyMask | SubstructureRedirectMask, &e);
    flush(d);
#endif
}
void curtain_close(SDL_Window *w) {
    if (!(SDL_GetWindowFlags(w) & SDL_WINDOW_SHOWN) || (!SDL_GetKeyboardFocus() && !changed)) return;
    changed = SDL_GetTicks() | 1;
    if (curtain) return;
    int x, y, width, height;
    SDL_GetWindowPosition(w, &x, &y); SDL_GetWindowSize(w, &width, &height);
    curtain = SDL_CreateWindow("KOTOR Reforged", x, y, width, height, SDL_WINDOW_TOOLTIP | SDL_WINDOW_BORDERLESS | SDL_WINDOW_SKIP_TASKBAR);
    SDL_Surface *s = curtain ? SDL_GetWindowSurface(curtain) : nullptr;
    if (!s) { note("no window to cover the desktop: %s", SDL_GetError()); curtain_drop(); return; }
    SDL_FillRect(s, nullptr, SDL_MapRGB(s->format, 0, 0, 0)); SDL_UpdateWindowSurface(curtain);
    since = SDL_GetTicks(); first_picture = 0;
}
void curtain_front(SDL_Window *w) {
    first_picture = 0;
    if (changed) { changed = tried = SDL_GetTicks() | 1; ask_for_front(w); }
}
void curtain_open(SDL_Window *) { if (curtain && in_place()) curtain_drop(); }
void curtain_drop() { if (curtain) SDL_DestroyWindow(curtain); curtain = nullptr; }
void curtain_poll(SDL_Window *w) {
    const u32 now = SDL_GetTicks();
    if (curtain && now - since > LONGEST) curtain_drop();
    if (!changed || !w) return;
    if (SDL_GetKeyboardFocus() == w || now - changed > 3000) { changed = 0; return; }
    if (now - tried > 250) { tried = now; ask_for_front(w); }
}
#endif
