// The window before the game: its folder, the picture, the sound, the controller. And the places of our own files.
#pragma once
#include <memory>
#include <string>
#include <vector>
enum Language { SYSTEM, ITALIAN, ENGLISH };
Language language_now();
void language_choose(Language l);               // and remembers it
bool italian();                                 // chosen, or the one of the system
inline const char *say(const char *it, const char *en) { return italian() ? it : en; }

// Next to the program, or in the folder of the user when that place cannot be written, as in an AppImage
// `data`, or the variable RECOMPLAUNCHER_DATA: another folder for them, "" without it
void places_start(std::string data);
const std::string &program_place();             // both end with a slash
const std::string &user_place();
std::vector<std::string> reforged_places();     // the folders `reforged` with files that we or the player add
std::string find_image();                       // kotor.img; "" when it has to be made
bool image_is_old();                            // made by another version of the converter
bool is_game(const std::string &folder);
std::string find_game();                        // the last one, or where GOG and Steam put it; ""
void remember_game(const std::string &folder);
std::string ask_folder();                       // with the dialog of the system; "" when given up
std::string ask_program();                      // a swkotor.exe
std::string ask_archive();                      // a zip, 7z or rar with a mod
bool can_ask();
void open_page(const char *address);            // in the browser
std::vector<std::string> download_places();     // where browsers put files
bool look_for_updates();                        // by itself, when the launcher opens
void look_for_updates(bool yes);                // and remembers it
std::string quoted(const std::string &word);     // for a command line of Windows
// Runs a program without a window of its own, and gives each line that it writes
int run_program(const std::vector<std::string> &words, void (*line)(const std::string &));

// A program that is asked and answers by lines, while the launcher goes on
class Talk {
public:
    bool start(const std::vector<std::string> &words);
    bool hear(std::string &line);               // false when there is nothing new
    bool over() const;                          // it ended, and all was heard
    void tell(const std::string &line);
    void end();                                 // it sees the end of its input, and closes
    ~Talk() { end(); }
private:
    struct Shared;
    std::shared_ptr<Shared> shared;
};
std::string own_program();
struct SDL_Window;
std::string window_number(SDL_Window *w);       // for another program that draws in it; "0" when it cannot

// The game is another process of this program: it wants memory at fixed places, which the launcher may have taken.
// Waits for its end and gives its code; -1 when it did not start
int run_game(const std::string &folder);

// Makes kotor.img without a window, for other launchers. Writes lines "progress 0.5 text". 0 when it is done,
// 13 for the encrypted program of Steam, 14 for one that is not GOG 1.03, 15 without the game, 1 for the rest
int prepare_game(const std::string &folder, const std::string &exe);

void launcher(std::string folder, bool mods = false);              // stays open during the game
