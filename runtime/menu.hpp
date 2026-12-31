// Our own rows in the menus of the game
#pragma once
#include "guest.hpp"
bool game_italian();           // the language of the texts of the game
struct Extent { i32 left, top, width, height; };
void menu_extent(const char *panel, Extent &e);         // where a part of this panel goes
