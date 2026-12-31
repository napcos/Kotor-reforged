// Moving through the menus with the arrows and with a controller
#pragma once
#include "guest.hpp"
enum : u32 { COMMAND_ACCEPT = 181, COMMAND_UP = 182, COMMAND_DOWN = 183, COMMAND_LEFT = 184, COMMAND_RIGHT = 185, COMMAND_ACCEPT_TOO = 187 };
void navigate_after();                      // the game has seen what was pressed last time
void navigate_typing(u32 command);          // an arrow or A, while a name may be being typed
bool navigate_before(u32 command);          // true when the game must not see this one
