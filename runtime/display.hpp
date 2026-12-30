// The size of the picture on the screen, and the size that the game believes it has.
#pragma once
struct Display {
    int width, height;          // of the window or of the screen
    bool full;
    int game_width, game_height;
};
// The game places its interface in pixels, for a screen 600 high. It gets one of that height, as wide as the
// shape of the real one needs, and the renderer makes everything larger.
const Display &display();
