// Where our files are, where the game is, and what the system does for the launcher.
#include "guest.hpp"
#include "launcher.hpp"
#include <SDL.h>
#include <SDL_syswm.h>
#include <atomic>
#include <deque>
#include <mutex>
#include <thread>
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
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
namespace fs = std::filesystem;

static std::string program, user;
const std::string &program_place() { return program; }
const std::string &user_place() { return user; }

static Language language = SYSTEM; static std::string last_game; static bool updates = true;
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

// kotor-reforged.txt: the folder of the game, then the language of the launcher if the player chose one, then "no updates" if it must not look for them
static void memory_read() {
    std::string lines[3];
    if (FILE *f = fopen((user + "kotor-reforged.txt").c_str(), "r")) {
        char line[4096];
        for (std::string &l : lines) if (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; l = line; }
        fclose(f);
    }
    last_game = lines[0]; language = lines[1] == "it" ? ITALIAN : lines[1] == "en" ? ENGLISH : SYSTEM; updates = lines[2] != "no updates";
}
static void memory_write() {
    if (FILE *f = fopen((user + "kotor-reforged.txt").c_str(), "w")) { fprintf(f, "%s\n%s\n%s", last_game.c_str(), language == ITALIAN ? "it" : language == ENGLISH ? "en" : "", updates ? "" : "no updates\n"); fclose(f); }
}
void language_choose(Language l) { language = l; memory_write(); }
bool look_for_updates() { return updates; }
void look_for_updates(bool yes) { updates = yes; memory_write(); }

void open_page(const char *address) { if (SDL_OpenURL(address)) note("no browser: %s", SDL_GetError()); }
// The folder of downloads of a Linux desktop has another name in each language, which is written here
static std::string linux_downloads(const std::string &home) {
    std::string found;
    if (FILE *f = fopen((home + "/.config/user-dirs.dirs").c_str(), "r")) {
        char line[1024];
        while (fgets(line, sizeof line, f)) {
            const std::string l = line, start = "XDG_DOWNLOAD_DIR=\"";
            if (l.compare(0, start.size(), start)) continue;
            found = l.substr(start.size(), l.find('"', start.size()) - start.size());
            if (!found.compare(0, 5, "$HOME")) found = home + found.substr(5);
#ifdef _WIN32
            else found = "Z:" + found;
#endif
        }
        fclose(f);
    }
    return found.empty() ? home + "/Downloads" : found;
}
std::vector<std::string> download_places() {
    std::vector<std::string> all;
#ifdef _WIN32
    static const GUID downloads = {0x374de290, 0x123f, 0x4565, {0x91, 0x64, 0x39, 0xc4, 0x92, 0x5e, 0x46, 0x7b}};
    PWSTR wide = nullptr;
    if (SHGetKnownFolderPath(downloads, 0, nullptr, &wide) == S_OK) {
        char text[MAX_PATH * 2] = {};
        if (WideCharToMultiByte(CP_ACP, 0, wide, -1, text, sizeof text - 1, nullptr, nullptr)) all.push_back(text);
    }
    CoTaskMemFree(wide);
    // With Wine and Proton the browser is the one of Linux: \??\unix\home\name
    if (const char *h = getenv("WINEHOMEDIR")) {
        std::string home = h;
        for (char &c : home) if (c == '\\') c = '/';
        const size_t unix_at = home.find("/unix/"), drive = home.find(':');
        if (unix_at != std::string::npos) all.push_back(linux_downloads("Z:" + home.substr(unix_at + 5)));
        else if (drive != std::string::npos && drive) all.push_back(linux_downloads(home.substr(drive - 1)));
    }
#else
    if (const char *home = getenv("HOME")) all.push_back(linux_downloads(home));
#endif
    std::vector<std::string> unique; std::error_code e;
    for (const std::string &p : all) {
        bool twice = false;
        for (const std::string &u : unique) twice = twice || fs::equivalent(p, u, e);
        if (!twice && fs::is_directory(p, e)) unique.push_back(p);
    }
    return unique;
}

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
std::string ask_archive() {
    char text[MAX_PATH] = {};
    OPENFILENAMEA o{};
    o.lStructSize = sizeof o; o.hwndOwner = GetForegroundWindow(); o.lpstrFile = text; o.nMaxFile = sizeof text;
    o.lpstrFilter = "zip, 7z, rar\0*.zip;*.7z;*.rar\0"; o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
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
std::string ask_archive() {
    return answer(has("kdialog") ? "kdialog --title Mod --getopenfilename \"$HOME\" '*.zip *.7z *.rar *.ZIP *.7Z *.RAR' 2>/dev/null" : "zenity --file-selection --title=Mod --file-filter='zip, 7z, rar | *.zip *.7z *.rar *.ZIP *.7Z *.RAR' 2>/dev/null");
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

// ---- Another program that answers
struct Talk::Shared {
    std::mutex lock; std::deque<std::string> lines; bool over = false;
#ifdef _WIN32
    HANDLE in = nullptr, out = nullptr;
    bool read(char &c) { DWORD n; return ReadFile(out, &c, 1, &n, nullptr) && n; }
    ~Shared() { if (in) CloseHandle(in); if (out) CloseHandle(out); }
#else
    int in = -1, out = -1; pid_t child = -1;
    bool read(char &c) { return ::read(out, &c, 1) == 1; }
    ~Shared() { if (in >= 0) close(in); if (out >= 0) close(out); }
#endif
};
bool Talk::start(const std::vector<std::string> &words) {
    end();
    auto s = std::make_shared<Shared>();
#ifdef _WIN32
    std::string command;
    for (const std::string &w : words) command += (command.empty() ? "" : " ") + quoted(w);
    SECURITY_ATTRIBUTES a{sizeof a, nullptr, TRUE};
    HANDLE its_in, its_out;
    if (!CreatePipe(&its_in, &s->in, &a, 0)) return false;
    if (!CreatePipe(&s->out, &its_out, &a, 0)) { CloseHandle(its_in); return false; }
    SetHandleInformation(s->in, HANDLE_FLAG_INHERIT, 0); SetHandleInformation(s->out, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA i{};
    i.cb = sizeof i; i.dwFlags = STARTF_USESTDHANDLES; i.hStdInput = its_in; i.hStdOutput = its_out; i.hStdError = its_out;
    PROCESS_INFORMATION p{};
    const bool good = CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &i, &p);
    CloseHandle(its_in); CloseHandle(its_out);
    if (!good) return false;
    CloseHandle(p.hProcess); CloseHandle(p.hThread);
#else
    int down[2], up[2];
    if (pipe(down)) return false;
    if (pipe(up)) { close(down[0]); close(down[1]); return false; }
    std::vector<char *> list;
    for (const std::string &w : words) list.push_back(const_cast<char *>(w.c_str()));
    list.push_back(nullptr);
    signal(SIGPIPE, SIG_IGN);                   // it may close while we write
    s->child = fork();
    if (!s->child) { dup2(down[0], 0); dup2(up[1], 1); for (int f : {down[0], down[1], up[0], up[1]}) close(f); execv(list[0], list.data()); _exit(127); }
    close(down[0]); close(up[1]);
    s->in = down[1]; s->out = up[0];
    fcntl(s->in, F_SETFD, FD_CLOEXEC); fcntl(s->out, F_SETFD, FD_CLOEXEC);
    if (s->child < 0) return false;
#endif
    shared = s;
    std::thread([s] {
        std::string l;
        for (char c; s->read(c);) if (c == '\n') { std::lock_guard<std::mutex> g(s->lock); s->lines.push_back(l); l.clear(); } else if (c != '\r') l += c;
#ifndef _WIN32
        waitpid(s->child, nullptr, 0);
#endif
        std::lock_guard<std::mutex> g(s->lock);
        s->over = true;
    }).detach();
    return true;
}
bool Talk::hear(std::string &line) {
    if (!shared) return false;
    std::lock_guard<std::mutex> g(shared->lock);
    if (shared->lines.empty()) return false;
    line = shared->lines.front(); shared->lines.pop_front();
    return true;
}
bool Talk::over() const { if (!shared) return true; std::lock_guard<std::mutex> g(shared->lock); return shared->over && shared->lines.empty(); }
void Talk::tell(const std::string &line) {
    if (!shared) return;
    const std::string l = line + "\n";
#ifdef _WIN32
    DWORD n; WriteFile(shared->in, l.data(), DWORD(l.size()), &n, nullptr);
#else
    if (write(shared->in, l.data(), l.size()) < 0) note("no answer to %s", line.c_str());
#endif
}
void Talk::end() {
    if (!shared) return;
#ifdef _WIN32
    CloseHandle(shared->in); shared->in = nullptr;
#else
    close(shared->in); shared->in = -1;
#endif
    shared.reset();
}
std::string own_program() {
#ifdef _WIN32
    char self[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, self, sizeof self);
    return self;
#else
    std::error_code e;
    return fs::read_symlink("/proc/self/exe", e).string();
#endif
}
std::string window_number(SDL_Window *w) {
    SDL_SysWMinfo i;
    SDL_VERSION(&i.version);
    if (!SDL_GetWindowWMInfo(w, &i)) return "0";
#ifdef _WIN32
    return std::to_string(uintptr_t(i.info.win.window));
#elif defined(SDL_VIDEO_DRIVER_X11)
    return i.subsystem == SDL_SYSWM_X11 ? std::to_string(i.info.x11.window) : "0";
#else
    return "0";
#endif
}
