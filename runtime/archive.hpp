// Reads zip, 7z and rar files, for mods and updates.
#pragma once
#include "guest.hpp"
#include <atomic>
#include <functional>
#include <vector>
struct Packed { std::string name; u64 size; };          // the name has / between folders
bool is_archive(const std::string &file);               // by its name
// Both give "" when all went well, or what went wrong
std::string archive_list(const std::string &file, std::vector<Packed> &files);
// `place` says where the file with this number in the list goes; "" to leave it out. `done` gets the bytes written so far
std::string archive_extract(const std::string &file, const std::function<std::string(size_t)> &place, const std::function<void(u64)> &done, const std::atomic<bool> &cancel);
