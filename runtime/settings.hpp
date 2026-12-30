// Files of settings in the way of Windows, as swkotor.ini and our own kotor-reforged.ini in the folder of the game.
#pragma once
#include <string>
#include <utility>
#include <vector>
constexpr const char *GAME_SETTINGS = ".\\swkotor.ini", *OUR_SETTINGS = ".\\kotor-reforged.ini";
std::string setting(const char *file, const char *section, const char *name);      // "" without it
int setting(const char *file, const char *section, const char *name, int otherwise);
// Changes only these lines and leaves the others as they are; what is missing is added
bool settings_change(const char *file, const char *section, const std::vector<std::pair<std::string, std::string>> &values);
