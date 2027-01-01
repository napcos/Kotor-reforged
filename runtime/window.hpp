#pragma once
#include "guest.hpp"
struct SDL_Window;
SDL_Window *sdl_window();       // the visible window of the game, or a hidden one for a context
void input_poll();              // reads the events of the system; only on the first thread
// What a controller does as if it were the keyboard or the mouse. Keys: scan codes of SDL; buttons: left, right, middle
void input_key(int scancode, bool down, bool repeat = false, bool alt = false);
void input_motion(int x, int y, bool pointer);  // pointer: moves the arrow of the game too
void input_park();              // puts the pointer out of the way until it moves again
void input_button(int button, bool down);
void input_wheel(int steps);
SDL_Window *sdl_window_of(u32 window);
u32 window_samples(SDL_Window *w);              // for each pixel: 1, or more for antialiasing. Comes from the pixel format: 1, 2, 3, 4 for 1, 2, 4, 8
// Movies have their own window and thread. On X11 all threads share one queue of events, and SDL waits there
// for what it did to a window: held during such calls, so that no other thread takes the event.
// On Windows each thread has its own messages, and a lock could stop one that must answer another.
void movies_hold(bool on);                      // movie.cpp: stops the movies where they are, or goes on
struct VideoTurn { VideoTurn(); ~VideoTurn(); };
// How the picture of the game, which has a size of its own, is placed in the window: as large as fits, in the middle
struct Fit { int x, y, width, height, game_width, game_height; double scale; };
Fit fit(SDL_Window *w, int window_width, int window_height);
// Set by the renderer in use
extern uint32_t window_kind;                    // the flag of SDL for the windows it can draw on
extern void (*window_swap)(SDL_Window *w);
extern void (*window_closing)(SDL_Window *w);
