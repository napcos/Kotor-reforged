#pragma once
#include "guest.hpp"
struct SDL_Window;
SDL_Window *sdl_window();       // the visible window of the game, or a hidden one for a context
void input_poll();              // reads the events of the system; only on the first thread
