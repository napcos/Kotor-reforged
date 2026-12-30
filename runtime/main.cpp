// kotor-reforged [game folder]    needs kotor.img, made by tools/convert.py, next to the program
#include "files.hpp"
#include <SDL.h>
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv) {
    const char *l = getenv("KOTOR_LOG");
    logging = l && *l && *l != '0';
    const char *gl = getenv("KOTOR_OPENGL");
    if (gl && !std::strcmp(gl, "zink")) {
        SDL_setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 0);
        SDL_setenv("GALLIUM_DRIVER", "zink", 0);
    }
    const char *folder = argc > 1 ? argv[1] : ".";
    char *base = SDL_GetBasePath();
    std::string image = getenv("KOTOR_IMAGE") ? getenv("KOTOR_IMAGE") : std::string(base ? base : "") + "kotor.img";
    SDL_free(base);
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");      // Ctrl+C ends the program
    memory_start();
    u32 entry;
    image_load(image.c_str(), entry);
    files_start(folder);
    thread_start(0x800000);
    faults_start();
    note("starting at %s", where(entry).c_str());
    call(entry);
    return 0;
}
