// Our own interface during play: places, frames, icons and letters, in place of the ones of the game
#pragma once
#include "guest.hpp"
#include <string>
struct Extent;
bool hud_on();                                  // Hud=1 in our settings
std::string hud_folder();                       // where its pictures were made, for the files of the game; "" when it is off
bool hud_place(const std::string &control, Extent &e);     // the place of a control of the main interface
void hud_loaded(u32 panel);                     // all the controls are there: gives them our pictures

void hud_message(u32 panel, bool pause);        // the same for the message of the pause, or for what people around say

// The buttons of the controller, next to what they do
std::string prompts_folder();                   // as above, for their pictures
void prompts_hud(u32 panel, const Extent &target);     // the main interface is shown now; target: where the part that follows the target begins
struct PromptSize { int width, height; };       // of the picture with this name
PromptSize prompt_size(const std::string &name);
void prompts_draw(const std::string &folder, float scale);

// Draws every picture for this many pixels for each one of the game, and writes it to the folder
void hud_draw(const std::string &folder, float scale);
struct HudSizes { int name_width, name_line, menu_width, menu_height, map, slot_width, slot_height, leader_width, leader_height, friend_width, friend_height, queue_width, queue_height, message_width, message_height; };
extern HudSizes hud_sizes;
