// Our own rows in the menus of the game
#pragma once
#include "guest.hpp"
bool game_italian();           // the language of the texts of the game
bool game_cyrillic();          // they are in Russian, or in another language with the same letters
u32 game_letter(u8 byte);      // Unicode, of a letter of these texts: one byte each, in the Windows code page of the language; 0: none
u8 game_byte(u32 letter);      // the other way; 0: the game does not have it
struct Extent { i32 left, top, width, height; };
void menu_extent(const char *panel, Extent &e);         // where a part of this panel goes
