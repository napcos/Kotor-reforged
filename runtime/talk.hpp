// The panels of a conversation, with our menus on
#pragma once
#include "guest.hpp"
bool is_talk(u32 panel);
bool talk_draw(u32 panel, int &frames);     // before it is drawn: puts everything in its place, and says how many of our frames to draw. False: not to be drawn
