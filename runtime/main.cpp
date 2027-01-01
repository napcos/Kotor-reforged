// kotor-reforged               shows the launcher
// kotor-reforged [game folder] plays; needs kotor.img, made by tools/convert.py or by the launcher
#include "version.hpp"
#include "files.hpp"
#include "hud.hpp"
#include "menus.hpp"
#include "launcher.hpp"
#include "web.hpp"
#include <SDL.h>
#include <cstdio>
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
static LONG WINAPI crashed(EXCEPTION_POINTERS *p) {
    stop("error %lx in the runtime at %llx, address %llx", p->ExceptionRecord->ExceptionCode,
         (unsigned long long)p->ContextRecord->Rip - (unsigned long long)GetModuleHandleA(nullptr),
         p->ExceptionRecord->NumberParameters > 1 ? (unsigned long long)p->ExceptionRecord->ExceptionInformation[1] : 0);
}
#else
#include <unistd.h>
#endif

int main(int argc, char **argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--web")) return web_page(argc - 2, argv + 2);
    if (argc > 1 && !std::strcmp(argv[1], "--fetch")) return web_fetch(argc - 2, argv + 2);
#ifdef _WIN32
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");        // sizes in real pixels
#endif
    std::string game, data, exe;        // --game FOLDER --data FOLDER --program swkotor.exe, also written --game=FOLDER
    bool prepare = false, mods = false;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        auto value = [&](const char *name, std::string &to) {
            const size_t n = std::strlen(name);
            if (a.compare(0, n, name)) return false;
            if (a.size() == n && i + 1 < argc) to = argv[++i]; else if (a[n] == '=') to = a.substr(n + 1); else return false;
            return true;
        };
        if (a == "--prepare") prepare = true;
        else if (a == "--mods") mods = true;
        else if (!value("--game", game) && !value("--data", data) && !value("--program", exe)) {
            if (a[0] == '-') { fprintf(stderr, "usage: kotor-reforged [--game] FOLDER [--data FOLDER] [--mods | --prepare [--program swkotor.exe]]\n"); return 2; }
            game = a;
        }
    }
    places_start(data);
    if (prepare) return prepare_game(game, exe);
    if (mods) {             // the launcher at its page Mods, for other launchers
        launcher(game.empty() ? find_game() : game, true);
        return 0;
    }
    if (game.empty() && !getenv("KOTOR_QUIET")) {
        launcher(find_game());
        return 0;
    }
    const char *l = getenv("KOTOR_LOG");
    logging = l && *l && *l != '0';
#ifndef _WIN32
    if (!isatty(2))
#endif
    if (!l && !getenv("KOTOR_QUIET") && freopen((user_place() + "kotor-reforged.log").c_str(), "w", stderr)) {      // a double click: no place for messages
        setvbuf(stderr, nullptr, _IONBF, 0);
        logging = true;
    }
#ifdef _WIN32
    SetUnhandledExceptionFilter(crashed);
#endif
    const char *gl = getenv("KOTOR_OPENGL");
    if (gl && !std::strcmp(gl, "zink")) {
        SDL_setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 0);
        SDL_setenv("GALLIUM_DRIVER", "zink", 0);
    }
    const std::string folder = game.empty() ? find_game() : game;
    if (!is_game(folder)) stop(say("in \"%s\" non c'è il gioco: serve la cartella con il file chitin.key", "no game in \"%s\": give its folder, the one with chitin.key"), folder.c_str());
    note("KOTOR Reforged %s", VERSION);
    note("game in %s", folder.c_str());
    const std::string image = find_image();
    if (image.empty()) stop("%s", say("manca kotor.img: avvia il programma senza indicare la cartella e premi Gioca", "no kotor.img: start the program without a folder and press Play"));
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");    // movies: no OpenGL, whose contexts belong to one thread, when the window is of another
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");      // Ctrl+C ends the program
    memory_start();
    u32 entry;
    image_load(image.c_str(), entry);
    files_start(folder.c_str(), reforged_places());
    if (!SDL_WasInit(SDL_INIT_VIDEO) && SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) stop("SDL: %s", SDL_GetError());      // how large the screen is decides our pictures
    if (const std::string hud = hud_folder(); !hud.empty()) files_more(hud);
    if (const std::string prompts = prompts_folder(); !prompts.empty()) files_more(prompts);
    if (const std::string menus = menus_folder(); !menus.empty()) files_more(menus);
    thread_start(0x800000);
    faults_start();
    note("starting at %s", where(entry).c_str());
    call(entry);
    fflush(nullptr);
    std::_Exit(0);                                    // not return: threads of the game still wait for work, and the end of the program would wait for them
}
