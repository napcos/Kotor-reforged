// kotor-reforged               shows the launcher
// kotor-reforged [game folder] plays; needs kotor.img, made by tools/convert.py or by the launcher
#include "files.hpp"
#include "launcher.hpp"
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

// The game wants memory at fixed places, which the launcher and the libraries of the system may have taken: it starts afresh
static int start_again(const std::string &folder, char **argv) {
#ifdef _WIN32
    (void)argv;
    char self[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, self, sizeof self);
    std::string command = quoted(self) + " " + quoted(folder);
    STARTUPINFOA i{};
    i.cb = sizeof i;
    PROCESS_INFORMATION p{};
    if (!CreateProcessA(self, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &i, &p)) stop("cannot start the game");
    AllowSetForegroundWindow(p.dwProcessId);
    WaitForSingleObject(p.hProcess, INFINITE);          // Steam and Proton look at this program
    DWORD code = 1;
    GetExitCodeProcess(p.hProcess, &code);
    return int(code);
#else
    char *list[] = {argv[0], const_cast<char *>(folder.c_str()), nullptr};
    execv("/proc/self/exe", list);
    stop("cannot start the game");
#endif
}

int main(int argc, char **argv) {
#ifdef _WIN32
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");        // sizes in real pixels
#endif
    places_start();
    if (argc < 2 && !getenv("KOTOR_QUIET")) {
        const std::string chosen = launcher(find_game());
        return chosen.empty() ? 0 : start_again(chosen, argv);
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
    const std::string folder = argc > 1 ? argv[1] : find_game();
    if (!is_game(folder)) stop(say("in \"%s\" non c'è il gioco: serve la cartella con il file chitin.key", "no game in \"%s\": give its folder, the one with chitin.key"), folder.c_str());
    note("game in %s", folder.c_str());
    const std::string image = find_image();
    if (image.empty()) stop("%s", say("manca kotor.img: avvia il programma senza indicare la cartella e premi Gioca", "no kotor.img: start the program without a folder and press Play"));
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");      // Ctrl+C ends the program
    memory_start();
    u32 entry;
    image_load(image.c_str(), entry);
    files_start(folder.c_str(), reforged_places());
    thread_start(0x800000);
    faults_start();
    note("starting at %s", where(entry).c_str());
    call(entry);
    return 0;
}
