// Controllers: PlayStation, Xbox, Steam and all the others that SDL knows, for the game and for the launcher.
#pragma once
#include <string>

// What a button can do in the game, by the number of the command in keymap.2da of the game (0: nothing)
struct PadAction { const char *name; int id; const char *italian, *english; };
extern const PadAction pad_actions[];
extern const int pad_action_count;

// In the order of SDL_GameControllerButton, without the big button in the middle, and with the two triggers at the end
enum PadButton { PAD_A, PAD_B, PAD_X, PAD_Y, PAD_BACK, PAD_START, PAD_L3, PAD_R3, PAD_LB, PAD_RB, PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_LT, PAD_RT, PAD_BUTTONS };
enum PadLabels { PAD_AUTO, PAD_XBOX, PAD_PLAYSTATION, PAD_STEAM, PAD_LABELS };
extern const char *const pad_button_names[PAD_BUTTONS];             // in the file of settings
const char *pad_label(int button, PadLabels labels);                // as written on the controller

struct PadSettings {
    bool enabled = true, prompts = true, invert_x = false, invert_y = false, swap_sticks = false;
    int labels = PAD_AUTO, dead_zone = 15, sensitivity = 100;       // in percent
    int actions[2][PAD_BUTTONS];                                    // places in pad_actions; [1]: while the left shoulder button is held
    PadSettings();                                                  // with the buttons as we suggest them
    void read();
    bool write() const;
};

struct PadState { bool connected = false; bool button[PAD_BUTTONS]{}; float left[2]{}, right[2]{}; };   // -1..1, right and down positive
void pad_start();               // after SDL_Init
void pad_stop();                // leaves the controller to others, until pad_start
PadState pad_read();            // needs that somebody reads the events of SDL
std::string pad_name();         // "" without a controller
PadLabels pad_type();           // what the controller connected now is
void pad_poll(bool active);     // in the game: buttons become commands, keys and mouse; from input_poll
void pad_put_down();            // the player used the keyboard or the mouse
bool pad_hides_arrow();         // of the mouse: the controller is in use, and its stick does not move the arrow
void pad_arrow_gone();          // the game took the arrow away: the next time it is hidden again
// For the buttons shown on the screen (prompts.cpp): what the game does now, and whether the controller is what the player uses
enum PadContext { IN_PLAY, IN_MINIGAME, IN_MENU, IN_DIALOG, IN_FREELOOK, IN_MOVIE, IN_NOTHING };
struct PadShown { bool on = false, second = false; PadContext context = IN_NOTHING; PadLabels labels = PAD_XBOX; };
PadShown pad_shown();
bool pad_can_choose(int command);       // this command is a slot of actions with more than one thing: its button, held down, changes it
bool pad_choosing();                    // the name of what was chosen so is on the screen
const PadSettings &pad_settings();      // of the game
