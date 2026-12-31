// The files that the game keeps its panels in (GFF), and where they are
#pragma once
#include "guest.hpp"
#include <memory>
#include <string>
#include <vector>
namespace gff {
struct Struct;
struct Field {
    std::string name; u32 type = 0;
    std::string data;                   // as in the file: 4 bytes for what is small, else with its length in front
    std::vector<Struct> list;           // of a list, or the only one of a struct
};
struct Struct {
    u32 type = 0; std::vector<Field> fields;
    Field *find(const char *name);
    Field &get(const char *name, u32 type);             // made when it is not there
    Struct *part(const char *name);                     // a struct inside this one, or none
    void number(const char *name, i32 v);               // whole numbers, of the type they had
    i32 number(const char *name) const;
    void real(const char *name, float v);
    void resource(const char *name, const std::string &v);
    std::string text(const char *name) const;           // of a string or of the name of a resource
    void text(const char *name, const std::string &v);
    void color(const char *name, float r, float g, float b);
    bool color(const char *name, float (&c)[3]) const;
};
bool read(const std::string &bytes, Struct &top);
std::string write(const char *kind, const Struct &top);
}
// All the files of a type that come with the game, by name in small letters. Files of the player in "override" are not looked at
std::vector<std::pair<std::string, std::string>> game_files(u32 type);
// One file, by its name in small letters: of the player's "override", or of the game with its largest textures. "" when there is none
std::string game_file(const std::string &name, u32 type);
