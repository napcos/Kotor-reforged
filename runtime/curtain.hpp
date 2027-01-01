// Hides the desktop while the game changes from one window to another. To be called in a VideoTurn.
#pragma once
struct SDL_Window;
void curtain_close(SDL_Window *w);      // covers the place of a window, before it goes away or another takes its place
void curtain_front(SDL_Window *w);      // a new window is on the screen
void curtain_open(SDL_Window *w);       // and it has a picture: for each one
void curtain_drop();                    // at once, for a message to the player
void curtain_poll(SDL_Window *w);       // often, with the window in use, if any
