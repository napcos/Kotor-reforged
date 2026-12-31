// Our own look for the menus: the panels of the game with other places and pictures
#pragma once
#include "guest.hpp"
#include <set>
#include <string>
#include <utility>
#include <vector>
bool menus_on();                                // Menus=1 in our settings
std::string menus_folder();                     // where the changed panels and the pictures were made, for the files of the game; "" when it is off
void menus_loaded(u32 panel, const char *name); // all the controls of this panel are there, and its file is still open: adds our frames
std::vector<u32> menus_frames(u32 panel);        // the ones made for it
struct MenuSpace { int width, height; float scale; };       // a menu fills the screen: how large it is for the game, and pixels for each unit
MenuSpace menu_space();
void menus_draw(const std::string &folder, float scale);
const std::set<std::pair<int, int>> &menu_buttons();         // the sizes of the buttons in the panels made so far
std::string menu_button(int width, int height, bool lit);   // the name of their picture

// gl_vulkan.cpp: what is behind the menus that are opened during play
void play_keep();                               // the picture is as it is now
void play_show();
void play_forget();
void portraits_make(const std::string &folder); // portraits.cpp: the faces of the characters, from their models
