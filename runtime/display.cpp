// Modern screens: what the program assumes about sizes, replaced.
#include "guest.hpp"

// The game accepts five sizes, all but one 4:3; here any size from 800x600 up
static u32 size_is_good(u32 width, u32 height) { return width >= 800 && height >= 600; }

static const Replacement list[] = {
    {0x5f0c60, "size_is_good", stdcall<size_is_good>},
};
static Replacements replacements(list, std::size(list));
