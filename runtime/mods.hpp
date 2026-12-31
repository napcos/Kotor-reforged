// Mods in the folder `override` of the game: those that we know, and those that the player adds.
#pragma once
#include "archive.hpp"
struct KnownMod {
    const char *id, *name, *italian, *english;  // what it does
    const char *page;                           // about it
    const char *file;                           // from where it comes at once, or nullptr
    const char *mirrors;                        // where the player chooses from where to download it
    bool (*is_file)(const std::string &name);   // whether a file, in lower case, looks like its archive
};
extern const std::vector<KnownMod> known_mods;

struct Mod { std::string id, name; bool on = false; int order = 0; std::vector<std::string> files; };
std::vector<Mod> mods_list(const std::string &game);           // in the order in which they were installed

// What an archive would put in `override`
struct ModContent {
    std::string wrong;                          // why it cannot be installed
    struct Choice { std::string folder; std::vector<size_t> files; u64 size = 0; };
    std::vector<Choice> choices;                // more than one: folders with files of the same names, and the player takes one
    std::vector<std::string> names;             // of all the files, without folders
    int left_out = 0;                           // files for other folders of the game
};
ModContent mod_look(const std::string &archive);
// These give "" or what went wrong. A mod that is there already is replaced
std::string mod_install(const std::string &game, const std::string &archive, const ModContent &content, size_t choice, const std::string &id, const std::string &name, const std::function<void(int)> &percent, const std::atomic<bool> &cancel);
std::string mod_turn(const std::string &game, const std::string &id, bool on);
std::string mod_remove(const std::string &game, const std::string &id);
std::string mod_id(const std::string &archive);                // for one that we do not know
