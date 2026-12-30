#pragma once
#include "guest.hpp"
struct SDL_Window;
SDL_Window *sdl_window();       // the visible window of the game, or a hidden one for a context
void input_poll();              // reads the events of the system; only on the first thread
SDL_Window *sdl_window_of(u32 window);
void grow_to_game(u32 window);  // a movie as large as the game behind it
// Movies have their own window and thread. On X11 all threads share one queue of events, and SDL waits there
// for what it did to a window: held during such calls, so that no other thread takes the event.
// On Windows each thread has its own messages, and a lock could stop one that must answer another.
struct VideoTurn { VideoTurn(); ~VideoTurn(); };
// Set by the renderer in use
extern uint32_t window_kind;                    // the flag of SDL for the windows it can draw on
extern void (*window_swap)(SDL_Window *w);
extern void (*window_closing)(SDL_Window *w);
