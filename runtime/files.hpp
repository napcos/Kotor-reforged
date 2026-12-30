// Files as the program names them (C:\KOTOR\...), wherever the game folder is, in any letter case.
#pragma once
#include "guest.hpp"
#include <memory>
#include <vector>
struct Object { virtual ~Object() = default; };
u32 handle_new(std::shared_ptr<Object> object);
std::shared_ptr<Object> handle_get(u32 handle);
bool handle_close(u32 handle);
void files_start(const char *folder);
std::string host_path(const char *name);    // existing files are found in any letter case
std::vector<u8> handle_read(u32 handle, u32 size);     // from where the file is now
