// The size of the picture on the screen, and the size that the game believes it has.
#pragma once
#include <atomic>
#include <vector>
struct Display {
    int width, height;          // of the window, or of the part of the screen that the picture fills
    int window_width, window_height;    // with the black bars
    bool full;
    int game_width, game_height;
};
// The game places its interface in pixels and never makes it larger. It gets a screen with few lines, as wide as the
// shape of the real one needs, and the renderer makes everything larger. How many lines decides how large the interface is.
const Display &display();

// The formats of the picture to choose from: 0 is the one of the screen
struct PictureSize { int width, height; };
struct Format { const char *name; int width, height; };
extern const Format formats[4];
int format_from_settings();
bool of_format(PictureSize, int format);
PictureSize largest_picture(int format, PictureSize screen);       // of this format, that fits in the screen
std::vector<PictureSize> sizes_of_format(int format, PictureSize screen);

// The sizes in the format in use, and the size in use: how finely the picture is drawn
const std::vector<PictureSize> &picture_sizes();
unsigned picture_size();
// What the options of the game offer. The places of the interface are decided at the start, so another format, with its sizes, is for the next one
int format_chosen();
void format_choose(int format);
const std::vector<PictureSize> &offered_sizes();
unsigned offered_size();
void offered_size_choose(unsigned n);
// Menus that fill the screen are made for 600 lines. When the game has more, they are drawn larger, about the middle:
// how much, in the picture now on the screen. 1: not a menu
extern std::atomic<float> menu_zoom;
