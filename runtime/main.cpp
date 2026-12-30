// kotor-reforged [game folder]    needs kotor.img, made by tools/convert.py, next to the program
#include "files.hpp"
#include <SDL.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#ifndef RRF_SUBKEY_WOW6432KEY          // some versions of mingw leave it out
#define RRF_SUBKEY_WOW6432KEY 0x00020000
#endif
#include <shlobj.h>

static std::string registry(HKEY root, const char *key, const char *name) {
    char text[MAX_PATH] = {};
    DWORD size = sizeof text - 1;
    return RegGetValueA(root, key, name, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY, nullptr, text, &size) ? "" : text;
}
static std::string ask() {
    CoInitialize(nullptr);
    BROWSEINFOA b{};
    b.lpszTitle = "Scegli la cartella di Knights of the Old Republic (quella con il file chitin.key)";
    b.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_NONEWFOLDERBUTTON;
    char text[MAX_PATH] = {};
    if (PIDLIST_ABSOLUTE chosen = SHBrowseForFolderA(&b)) { SHGetPathFromIDListA(chosen, text); CoTaskMemFree(chosen); }
    return text;
}
static void warn(const char *text) { MessageBoxA(nullptr, text, "KOTOR Reforged", MB_ICONWARNING); }
static LONG WINAPI crashed(EXCEPTION_POINTERS *p) {
    stop("error %lx in the runtime at %llx, address %llx", p->ExceptionRecord->ExceptionCode,
         (unsigned long long)p->ContextRecord->Rip - (unsigned long long)GetModuleHandleA(nullptr),
         p->ExceptionRecord->NumberParameters > 1 ? (unsigned long long)p->ExceptionRecord->ExceptionInformation[1] : 0);
}
#else
#include <unistd.h>
static std::string ask() {          // with the tool of the desktop: KDE or GNOME
    char text[4096] = {};
    FILE *p = popen("kdialog --title 'KOTOR: la cartella con chitin.key' --getexistingdirectory \"$HOME\" 2>/dev/null || "
                    "zenity --file-selection --directory --title='KOTOR: la cartella con chitin.key' 2>/dev/null", "r");
    if (!p) return "";
    if (fgets(text, sizeof text, p)) text[strcspn(text, "\n")] = 0;
    pclose(p);
    return text;
}
static void warn(const char *text) { SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "KOTOR Reforged", text, nullptr); }
#endif

static bool is_game(const std::string &folder) { std::error_code e; return !folder.empty() && std::filesystem::exists(folder + "/chitin.key", e); }

// Where the game is: here, next to the program, where it was last time, or where GOG and Steam put it
static std::string find_game(const std::string &base) {
    if (is_game(".")) return ".";
    if (is_game(base)) return base;
    const std::string memory = base + "kotor-reforged.txt";
    char line[1024] = {};
    if (FILE *f = fopen(memory.c_str(), "r")) { if (fgets(line, sizeof line, f)) line[strcspn(line, "\r\n")] = 0; fclose(f); }
    if (is_game(line)) return line;
#ifdef _WIN32
    const std::string places[] = {
             registry(HKEY_LOCAL_MACHINE, "SOFTWARE\\GOG.com\\Games\\1207666283", "path"),
             registry(HKEY_LOCAL_MACHINE, "SOFTWARE\\Valve\\Steam", "InstallPath") + "\\steamapps\\common\\swkotor",
             std::string("C:\\GOG Games\\Star Wars - KotOR") };
#else
    const std::string home = getenv("HOME") ? getenv("HOME") : "";
    const std::string places[] = {
        home + "/.local/share/Steam/steamapps/common/swkotor", home + "/.steam/steam/steamapps/common/swkotor",
        home + "/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common/swkotor", home + "/GOG Games/Star Wars - KotOR" };
#endif
    for (const std::string &folder : places)
        if (is_game(folder)) return folder;
    if (!getenv("KOTOR_QUIET"))
        for (std::string folder; !(folder = ask()).empty();) {
            if (!is_game(folder)) { warn("In questa cartella non c'e' il gioco: manca il file chitin.key."); continue; }
            if (FILE *f = fopen(memory.c_str(), "w")) { fprintf(f, "%s\n", folder.c_str()); fclose(f); }
            return folder;
        }
    stop("no game found: give its folder, the one with chitin.key");
}

int main(int argc, char **argv) {
    char *path = SDL_GetBasePath();
    const std::string base = path ? path : "";
    SDL_free(path);
    const char *l = getenv("KOTOR_LOG");
    logging = l && *l && *l != '0';
#ifndef _WIN32
    if (!isatty(2))
#endif
    if (!l && !getenv("KOTOR_QUIET") && freopen((base + "kotor-reforged.log").c_str(), "w", stderr)) {      // a double click: no place for messages
        setvbuf(stderr, nullptr, _IONBF, 0);
        logging = true;
    }
#ifdef _WIN32
    SetUnhandledExceptionFilter(crashed);
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");        // sizes in real pixels
#endif
    const char *gl = getenv("KOTOR_OPENGL");
    if (gl && !std::strcmp(gl, "zink")) {
        SDL_setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 0);
        SDL_setenv("GALLIUM_DRIVER", "zink", 0);
    }
    const std::string folder = argc > 1 ? argv[1] : find_game(base);
    note("game in %s", folder.c_str());
    std::string image = getenv("KOTOR_IMAGE") ? getenv("KOTOR_IMAGE") : base + "kotor.img";
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");      // Ctrl+C ends the program
    memory_start();
    u32 entry;
    image_load(image.c_str(), entry);
    files_start(folder.c_str(), base + "reforged");
    thread_start(0x800000);
    faults_start();
    note("starting at %s", where(entry).c_str());
    call(entry);
    return 0;
}
