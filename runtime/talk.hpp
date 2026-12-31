// The panels of a conversation, with our menus on
#pragma once
#include "guest.hpp"
bool is_talk(u32 panel);
bool talk_draw(u32 panel, u32 &frame);      // before it is drawn: puts everything in its place. False: not to be drawn
