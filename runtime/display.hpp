// The size of the picture on the screen, and the size that the game believes it has.
#pragma once
#include <atomic>
#include <vector>
struct Display {
    int width, height;          // of the window or of the screen
    bool full;
    int game_width, game_height;
};
// The game places its interface in pixels and never makes it larger. It gets a screen with few lines, as wide as the
// shape of the real one needs, and the renderer makes everything larger. How many lines decides how large the interface is.
const Display &display();

// The sizes to choose from in the options of the game, and the one in use: how finely the picture is drawn. All have the shape of the screen
struct PictureSize { int width, height; };
const std::vector<PictureSize> &picture_sizes();
unsigned picture_size();
void picture_size_choose(unsigned n);
// Menus that fill the screen are made for 600 lines. When the game has more, they are drawn larger, about the middle:
// how much, in the picture now on the screen. 1: not a menu
extern std::atomic<float> menu_zoom;
