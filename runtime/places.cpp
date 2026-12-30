// Where our files are, where the game is, and what the system does for the launcher.
#include "guest.hpp"
#include "launcher.hpp"
#include <SDL.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#ifndef RRF_SUBKEY_WOW6432KEY          // some versions of mingw leave it out
#define RRF_SUBKEY_WOW6432KEY 0x00020000
#endif
#include <commdlg.h>
#include <shlobj.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif
namespace fs = std::filesystem;

static std::string program, user;
const std::string &program_place() { return program; }
const std::string &user_place() { return user; }

static Language language = SYSTEM; static std::string last_game;
bool italian() {
    static const bool system = [] {
        if (const char *l = getenv("KOTOR_LANGUAGE")) return !std::strncmp(l, "it", 2);
        SDL_Locale *l = SDL_GetPreferredLocales();
        const bool it = l && l->language && !std::strncmp(l->language, "it", 2);
        SDL_free(l);
        return it;
    }();
    return language == SYSTEM ? system : language == ITALIAN;
}
Language language_now() { return language; }

// kotor-reforged.txt: the folder of the game, and in the second line the language of the launcher if the player chose one
static void memory_read() {
    std::string lines[2];
    if (FILE *f = fopen((user + "kotor-reforged.txt").c_str(), "r")) {
        char line[4096];
        for (std::string &l : lines) if (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; l = line; }
        fclose(f);
    }
    last_game = lines[0]; language = lines[1] == "it" ? ITALIAN : lines[1] == "en" ? ENGLISH : SYSTEM;
}
static void memory_write() {
    if (FILE *f = fopen((user + "kotor-reforged.txt").c_str(), "w")) { fprintf(f, "%s\n%s", last_game.c_str(), language == ITALIAN ? "it\n" : language == ENGLISH ? "en\n" : ""); fclose(f); }
}
void language_choose(Language l) { language = l; memory_write(); }

static bool writable(const std::string &folder) {
    const std::string name = folder + "kotor-reforged.try";
    FILE *f = fopen(name.c_str(), "w");
    if (!f) return false;
    fclose(f);
    remove(name.c_str());
    return true;
}
void places_start(std::string data) {
    if (const char *d = SDL_getenv("RECOMPLAUNCHER_DATA"); d && data.empty()) data = d;
    if (char *p = SDL_GetBasePath()) { program = p; SDL_free(p); }
    user = program;
    if (getenv("APPIMAGE") || !writable(program))
        if (char *p = SDL_GetPrefPath(nullptr, "kotor-reforged")) { user = p; SDL_free(p); }
    if (!data.empty()) {
        std::error_code e;
        fs::create_directories(data, e);
        data = fs::absolute(data, e).string() + "/";
        if (writable(data)) { user = data; SDL_setenv("RECOMPLAUNCHER_DATA", data.c_str(), 1); }      // for the process of the game too
        else note("cannot write in %s", data.c_str());
    }
    memory_read();
}
std::vector<std::string> reforged_places() {
    std::vector<std::string> all;
    if (const char *image = getenv("APPIMAGE")) all.push_back((fs::path(image).parent_path() / "reforged").string());
    if (user != program) all.push_back(user + "reforged");
    all.push_back(program + "reforged");
    return all;
}
std::string find_image() {
    if (const char *i = getenv("KOTOR_IMAGE")) return i;
    std::error_code e;
    for (const std::string &p : {user, program}) if (fs::exists(p + "kotor.img", e)) return p + "kotor.img";
    return "";
}
static std::string first_line(const std::string &file) {
    char line[256] = {};
    if (FILE *f = fopen(file.c_str(), "r")) { if (fgets(line, sizeof line, f)) line[strcspn(line, "\r\n")] = 0; fclose(f); }
    return line;
}
bool image_is_old() {
    const std::string mine = first_line(program + "converter/version"), its = first_line(find_image() + ".version");
    return !mine.empty() && !its.empty() && mine != its;
}

bool is_game(const std::string &folder) { std::error_code e; return !folder.empty() && fs::exists(fs::path(folder) / "chitin.key", e); }
#ifdef _WIN32
static std::string registry(HKEY root, const char *key, const char *name) {
    char text[MAX_PATH] = {};
    DWORD size = sizeof text - 1;
    return RegGetValueA(root, key, name, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY, nullptr, text, &size) ? "" : text;
}
#endif
std::string find_game() {
    std::vector<std::string> places = {last_game, ".", program};
    if (const char *image = getenv("APPIMAGE")) places.push_back(fs::path(image).parent_path().string());
#ifdef _WIN32
    places.push_back(registry(HKEY_LOCAL_MACHINE, "SOFTWARE\\GOG.com\\Games\\1207666283", "path"));
    places.push_back(registry(HKEY_LOCAL_MACHINE, "SOFTWARE\\Valve\\Steam", "InstallPath") + "\\steamapps\\common\\swkotor");
    places.push_back("C:\\GOG Games\\Star Wars - KotOR");
#else
    const std::string home = getenv("HOME") ? getenv("HOME") : "";
    for (const char *p : {"/.local/share/Steam/steamapps/common/swkotor", "/.steam/steam/steamapps/common/swkotor", "/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common/swkotor", "/GOG Games/Star Wars - KotOR"})
        places.push_back(home + p);
#endif
    std::error_code e;
    for (const std::string &p : places) if (is_game(p)) return fs::absolute(p, e).lexically_normal().string();
    return "";
}
void remember_game(const std::string &folder) { last_game = folder; memory_write(); }

#ifdef _WIN32
std::string quoted(const std::string &word) {   // a path ends with a backslash, which must not take the quote with it
    const size_t end = word.find_last_not_of('\\');
    return "\"" + word + std::string(end == std::string::npos ? word.size() : word.size() - 1 - end, '\\') + "\"";
}
bool can_ask() { return true; }
std::string ask_folder() {
    CoInitialize(nullptr);
    BROWSEINFOA b{};
    b.hwndOwner = GetForegroundWindow();
    b.lpszTitle = say("La cartella di Knights of the Old Republic (quella con il file chitin.key)", "The folder of Knights of the Old Republic (the one with the file chitin.key)");
    b.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_NONEWFOLDERBUTTON;
    char text[MAX_PATH] = {};
    if (PIDLIST_ABSOLUTE chosen = SHBrowseForFolderA(&b)) { SHGetPathFromIDListA(chosen, text); CoTaskMemFree(chosen); }
    return text;
}
std::string ask_program() {
    char text[MAX_PATH] = {};
    OPENFILENAMEA o{};
    o.lStructSize = sizeof o; o.hwndOwner = GetForegroundWindow(); o.lpstrFile = text; o.nMaxFile = sizeof text;
    o.lpstrFilter = "swkotor.exe\0*.exe\0"; o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameA(&o) ? text : "";
}
int run_program(const std::vector<std::string> &words, void (*line)(const std::string &)) {
    std::string command;
    for (const std::string &w : words) command += (command.empty() ? "" : " ") + quoted(w);
    SECURITY_ATTRIBUTES s{sizeof s, nullptr, TRUE};
    HANDLE read, write;
    if (!CreatePipe(&read, &write, &s, 0)) return -1;
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA i{};
    i.cb = sizeof i; i.dwFlags = STARTF_USESTDHANDLES; i.hStdOutput = i.hStdError = write;
    const HANDLE nothing = i.hStdInput = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &s, OPEN_EXISTING, 0, nullptr);      // Python wants one
    PROCESS_INFORMATION p{};
    const bool good = CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &i, &p);
    CloseHandle(write); CloseHandle(nothing);
    std::string text;
    char c; DWORD n;
    while (good && ReadFile(read, &c, 1, &n, nullptr) && n) if (c == '\n') { line(text); text.clear(); } else if (c != '\r') text += c;
    CloseHandle(read);
    if (!good) return -1;
    if (!text.empty()) line(text);
    WaitForSingleObject(p.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(p.hProcess, &code);
    CloseHandle(p.hProcess); CloseHandle(p.hThread);
    return int(code);
}
int run_game(const std::string &folder) {
    char self[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, self, sizeof self);
    std::string command = quoted(self) + " " + quoted(folder);
    STARTUPINFOA i{};
    i.cb = sizeof i;
    PROCESS_INFORMATION p{};
    if (!CreateProcessA(self, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &i, &p)) return -1;
    AllowSetForegroundWindow(p.dwProcessId);
    WaitForSingleObject(p.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(p.hProcess, &code);
    CloseHandle(p.hProcess); CloseHandle(p.hThread);
    return int(code);
}
#else
int run_game(const std::string &folder) {
    char name[] = "kotor-reforged", *list[] = {name, const_cast<char *>(folder.c_str()), nullptr};
    const pid_t child = fork();
    if (!child) { execv("/proc/self/exe", list); _exit(127); }
    int code = 0;
    if (child < 0 || waitpid(child, &code, 0) != child) return -1;
    return WIFEXITED(code) ? WEXITSTATUS(code) : 128 + WTERMSIG(code);
}
static std::string answer(const std::string &command) {
    char text[4096] = {};
    FILE *p = popen(command.c_str(), "r");
    if (!p) return "";
    if (fgets(text, sizeof text, p)) text[strcspn(text, "\n")] = 0;
    pclose(p);
    return text;
}
static bool has(const char *program) { return !answer(std::string("command -v ") + program).empty(); }
bool can_ask() { static const bool can = has("kdialog") || has("zenity"); return can; }
std::string ask_folder() {          // with the tool of the desktop: KDE or GNOME
    const std::string title = say("'KOTOR: la cartella con chitin.key'", "'KOTOR: the folder with chitin.key'");
    return answer(has("kdialog") ? "kdialog --title " + title + " --getexistingdirectory \"$HOME\" 2>/dev/null" : "zenity --file-selection --directory --title=" + title + " 2>/dev/null");
}
std::string ask_program() {
    return answer(has("kdialog") ? "kdialog --title swkotor.exe --getopenfilename \"$HOME\" '*.exe *.EXE' 2>/dev/null" : "zenity --file-selection --title=swkotor.exe 2>/dev/null");
}
int run_program(const std::vector<std::string> &words, void (*line)(const std::string &)) {
    int ends[2];
    if (pipe(ends)) return -1;
    std::vector<char *> list;
    for (const std::string &w : words) list.push_back(const_cast<char *>(w.c_str()));
    list.push_back(nullptr);
    const pid_t child = fork();
    if (!child) { dup2(ends[1], 1); dup2(ends[1], 2); close(ends[0]); close(ends[1]); execv(list[0], list.data()); _exit(127); }
    close(ends[1]);
    if (child < 0) { close(ends[0]); return -1; }
    FILE *f = fdopen(ends[0], "r");
    std::string text;
    for (int c; (c = fgetc(f)) != EOF;) if (c == '\n') { line(text); text.clear(); } else text += char(c);
    if (!text.empty()) line(text);
    fclose(f);
    int code = 0;
    waitpid(child, &code, 0);
    return WIFEXITED(code) ? WEXITSTATUS(code) : -1;
}
#endif
