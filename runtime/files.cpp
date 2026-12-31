#include "files.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <map>
#include <mutex>
#include <vector>
#ifdef _WIN32
#include <io.h>
#define fseeko _fseeki64
#define ftello _ftelli64
#define ftruncate _chsize_s
#define fileno _fileno
#else
#include <unistd.h>
#endif
namespace fs = std::filesystem;

namespace {
constexpr u32 INVALID = 0xffffffff;
std::mutex lock;
std::map<u32, std::shared_ptr<Object>> handles;
u32 next_handle = 0x1000;
fs::path root;
std::vector<fs::path> ours;            // the first one that has a file wins

struct File : Object {
    FILE *f = nullptr; bool standard = false; int last = 0; std::string name; std::mutex lock;
    ~File() override { if (f && !standard) fclose(f); }
    void turn(int what) { if (last && last != what) fseeko(f, 0, SEEK_CUR); last = what; }   // C needs this between reads and writes
};
struct Search : Object { std::vector<fs::path> found; size_t next = 0; };

std::string lower(std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
u32 fail(u32 error, u32 result = 0) { guest->error = error; return result; }

// the parts of a name below C:\, with "." and ".." solved; relative names are in C:\KOTOR
std::vector<std::string> parts(const char *name) {
    std::string s = name;
    std::replace(s.begin(), s.end(), '\\', '/');
    std::vector<std::string> out{"KOTOR"};
    if (s.size() > 1 && s[1] == ':') { s.erase(0, 2); if (!s.empty() && s[0] == '/') out.clear(); }
    else if (!s.empty() && s[0] == '/') out.clear();
    for (size_t i = 0; i <= s.size();) {
        size_t e = std::min(s.find('/', i), s.size());
        std::string p = s.substr(i, e - i);
        i = e + 1;
        if (p == "..") { if (!out.empty()) out.pop_back(); }
        else if (!p.empty() && p != ".") out.push_back(p);
    }
    return out;
}
std::string windows_name(const char *name) {
    std::string s = "C:";
    for (auto &p : parts(name)) s += "\\" + p;
    return s.size() == 2 ? "C:\\" : s;
}

constexpr u64 EPOCH = 116444736000000000ull;       // 1601 to 1970, in units of 100 ns
u64 file_time(const fs::path &p) {
    std::error_code e;
    auto t = fs::last_write_time(p, e);
    if (e) return EPOCH;
    auto s = std::chrono::system_clock::now() + std::chrono::duration_cast<std::chrono::system_clock::duration>(t - fs::file_time_type::clock::now());
    return EPOCH + u64(std::chrono::duration_cast<std::chrono::nanoseconds>(s.time_since_epoch()).count() / 100);
}
u32 attributes(const fs::path &p) {
    std::error_code e;
    auto s = fs::status(p, e);
    if (e || !fs::exists(s)) return INVALID;
    return fs::is_directory(s) ? 0x10 : 0x20;
}
bool matches(const char *p, const char *s) {
    for (; *p; p++, s++) {
        if (*p == '*') { while (*p == '*') p++; if (!*p) return true; for (; *s; s++) if (matches(p, s)) return true; return !std::strcmp(p, ".") || !std::strcmp(p, ".*"); }   // "*.*" also means names without a dot
        if (!*s) return p[0] == '.' && p[1] == '*' && !p[2];
        if (*p != '?' && *p != *s) return false;
    }
    return !*s;
}
}

u32 handle_new(std::shared_ptr<Object> o) { std::lock_guard<std::mutex> l(lock); handles[next_handle += 4] = std::move(o); return next_handle; }
std::shared_ptr<Object> handle_get(u32 h) { std::lock_guard<std::mutex> l(lock); auto i = handles.find(h); return i == handles.end() ? nullptr : i->second; }
bool handle_close(u32 h) {
    std::shared_ptr<Object> o;          // destroyed after the lock is released
    std::lock_guard<std::mutex> l(lock);
    auto i = handles.find(h);
    if (i == handles.end()) return false;
    o = i->second; handles.erase(i);
    return true;
}
static std::shared_ptr<File> file(u32 h) { return std::dynamic_pointer_cast<File>(handle_get(h)); }

void files_start(const char *folder, const std::vector<std::string> &more) {
    root = fs::absolute(folder);
    ours.assign(more.begin(), more.end());
    int n = 0;
    for (FILE *f : {stdin, stdout, stderr}) { auto s = std::make_shared<File>(); s->f = f; s->standard = true; handles[0x10 + 4 * n++] = s; }
}

void files_more(const std::string &folder) { ours.push_back(folder); }

// Our own files are in the "override" folder of the game too, unless the player has one of the same name there.
static bool is_override(const std::vector<std::string> &p) { return p.size() > 1 && lower(p[0]) == "kotor" && lower(p[1]) == "override"; }
std::string our_path(const char *name) {
    std::error_code e;
    for (const fs::path &p : ours) if (fs::is_regular_file(p / name, e)) return (p / name).string();
    return "";
}
static std::string stem(const fs::path &p) { return lower(p.stem().string()); }

std::string host_path(const char *name) {
    auto p = parts(name);
    fs::path path = root;
    size_t i = 1;
    if (p.empty() || lower(p[0]) != "kotor") { path = root / "drive_c"; i = 0; }
    for (; i < p.size(); i++) {
        std::error_code e;
        fs::path next = path / p[i];
        if (!fs::exists(next, e)) {
            std::string want = lower(p[i]);
            for (auto it = fs::directory_iterator(path, e); !e && it != fs::directory_iterator(); it.increment(e))
                if (lower(it->path().filename().string()) == want) { next = it->path(); break; }
        }
        path = next;
    }
    std::error_code e;
    if (p.size() == 3 && is_override(p) && !fs::exists(path, e)) if (const std::string o = our_path(p[2].c_str()); !o.empty()) return o;
    return path.string();
}

static u32 win_CreateFileA(const char *name, u32 access, u32, u32, u32 how, u32, u32) {
    std::string path = host_path(name);
    std::error_code e;
    bool there = fs::exists(path, e), write = access & 0x50000000;
    if (there && fs::is_directory(path, e)) return fail(5, INVALID);
    if (how == 1 && there) return fail(80, INVALID);
    if ((how == 3 || how == 5) && !there) { note("no file %s", name); return fail(2, INVALID); }
    const char *mode = how == 2 || how == 5 || !there ? "w+b" : write ? "r+b" : "rb";
    auto f = std::make_shared<File>();
    f->name = path;
    f->f = fopen(path.c_str(), mode);
    if (!f->f) return fail(errno == ENOENT ? 3 : 5, INVALID);
    guest->error = there && (how == 2 || how == 4) ? 183 : 0;
    return handle_new(f);
}
static u32 win_ReadFile(u32 h, void *to, u32 n, u32 *done, u32) {
    auto f = file(h);
    if (!f) return fail(6);
    std::lock_guard<std::mutex> l(f->lock);
    f->turn(1);
    u32 got = u32(fread(to, 1, n, f->f));
    if (done) *done = got;
    return 1;
}
std::vector<u8> handle_read(u32 h, u32 size) {
    std::vector<u8> data(size);
    u32 done = 0;
    win_ReadFile(h, data.data(), size, &done, 0);
    data.resize(done);
    return data;
}
static u32 win_WriteFile(u32 h, const void *from, u32 n, u32 *done, u32) {
    auto f = file(h);
    if (!f) return fail(6);
    std::lock_guard<std::mutex> l(f->lock);
    f->turn(2);
    u32 put = u32(fwrite(from, 1, n, f->f));
    if (done) *done = put;
    return put == n ? 1 : fail(112);
}
static u32 win_SetFilePointer(u32 h, i32 low_part, i32 *high, u32 from) {
    auto f = file(h);
    if (!f || f->standard) return fail(6, INVALID);
    std::lock_guard<std::mutex> l(f->lock);
    int64_t offset = high ? int64_t(u64(u32(*high)) << 32 | u32(low_part)) : low_part;
    if (fseeko(f->f, offset, from == 0 ? SEEK_SET : from == 1 ? SEEK_CUR : SEEK_END)) return fail(131, INVALID);
    f->last = 0;
    int64_t now = ftello(f->f);
    if (high) *high = i32(now >> 32);
    guest->error = 0;
    return u32(now);
}
static u32 win_SetEndOfFile(u32 h) {
    auto f = file(h);
    if (!f) return fail(6);
    std::lock_guard<std::mutex> l(f->lock);
    fflush(f->f);
    return ftruncate(fileno(f->f), ftello(f->f)) == 0;
}
static u32 win_FlushFileBuffers(u32 h) { auto f = file(h); if (!f) return fail(6); return fflush(f->f) == 0; }
static u32 win_GetFileType(u32 h) { auto f = file(h); return !f ? fail(6) : f->standard ? 2 : 1; }
static u32 win_GetStdHandle(u32 n) { return n >= 0xfffffff4 ? 0x10 + 4 * (0xfffffff6 - n) : INVALID; }
static u32 win_SetStdHandle(u32, u32) { return 1; }
static u32 win_CloseHandle(u32 h) { return handle_close(h) ? 1 : fail(6); }
static u32 win_DeleteFileA(const char *n) { std::error_code e; return fs::remove(host_path(n), e) ? 1 : fail(2); }
static u32 win_MoveFileA(const char *a, const char *b) {
    std::error_code e;
    if (fs::exists(host_path(b), e)) return fail(183);
    fs::rename(host_path(a), host_path(b), e);
    return e ? fail(2) : 1;
}
static u32 win_CopyFileA(const char *a, const char *b, u32 keep) {
    std::error_code e;
    fs::copy_file(host_path(a), host_path(b), keep ? fs::copy_options::none : fs::copy_options::overwrite_existing, e);
    return e ? fail(2) : 1;
}
static u32 win_CreateDirectoryA(const char *n, u32) {
    std::error_code e; std::string p = host_path(n);
    if (fs::exists(p, e)) return fail(183);
    return fs::create_directory(p, e) ? 1 : fail(3);
}
static u32 win_RemoveDirectoryA(const char *n) {
    std::error_code e; std::string p = host_path(n);
    if (!fs::is_directory(p, e)) return fail(3);
    return fs::remove(p, e) ? 1 : fail(145);
}
static u32 win_GetFileAttributesA(const char *n) { u32 a = attributes(host_path(n)); return a == INVALID ? fail(2, INVALID) : a; }
static u32 win_SetFileAttributesA(const char *n, u32) { return attributes(host_path(n)) == INVALID ? fail(2) : 1; }

struct FindData { u32 attributes; u64 times[3]; u32 size_high, size_low, reserved[2]; char name[260], short_name[14]; } __attribute__((packed));
static_assert(sizeof(FindData) == 318);
static bool next_found(Search &s, FindData *out) {
    if (s.next >= s.found.size()) { guest->error = 18; return false; }
    const fs::path &p = s.found[s.next++];
    std::memset(out, 0, sizeof *out);
    std::error_code e;
    out->attributes = attributes(p);
    u64 size = out->attributes == 0x20 ? fs::file_size(p, e) : 0, time = file_time(p);
    for (int i = 0; i < 3; i++) out->times[i] = time;
    out->size_high = u32(size >> 32); out->size_low = u32(size);
    std::string name = p.filename().string();
    if (name.empty()) name = ".";
    snprintf(out->name, sizeof out->name, "%s", name.c_str());
    return true;
}
static u32 win_FindFirstFileA(const char *name, FindData *out) {
    std::string n = name;
    size_t cut = n.find_last_of("\\/:");
    std::string folder = cut == std::string::npos ? "." : n.substr(0, cut + 1), pattern = lower(cut == std::string::npos ? n : n.substr(cut + 1));
    auto s = std::make_shared<Search>();
    std::error_code e;
    fs::path host = host_path(folder.c_str());
    if (matches(pattern.c_str(), "..") && pattern.find('*') != std::string::npos) { s->found.push_back(host / "."); s->found.push_back(host / ".."); }
    size_t dots = s->found.size();
    for (auto it = fs::directory_iterator(host, e); !e && it != fs::directory_iterator(); it.increment(e))
        if (matches(pattern.c_str(), lower(it->path().filename().string()).c_str())) s->found.push_back(it->path());
    if (auto p = parts(folder.c_str()); p.size() == 2 && is_override(p)) {
        for (const fs::path &place : ours) {
            std::vector<std::string> theirs;
            for (const fs::path &f : s->found) theirs.push_back(stem(f));
            for (auto it = fs::directory_iterator(place, e); !e && it != fs::directory_iterator(); it.increment(e)) if (matches(pattern.c_str(), lower(it->path().filename().string()).c_str()) && std::find(theirs.begin(), theirs.end(), stem(it->path())) == theirs.end()) s->found.push_back(it->path());
        }
    }
    std::sort(s->found.begin() + dots, s->found.end(), [](const fs::path &a, const fs::path &b) { return lower(a.string()) < lower(b.string()); });
    if (!next_found(*s, out)) return fail(2, INVALID);
    return handle_new(s);
}
static u32 win_FindNextFileA(u32 h, FindData *out) { auto s = std::dynamic_pointer_cast<Search>(handle_get(h)); return s ? next_found(*s, out) : fail(6); }
static u32 win_FindClose(u32 h) { return handle_close(h) ? 1 : fail(6); }

static u32 copy_name(const std::string &s, u32 size, char *to) {
    if (size <= s.size()) return u32(s.size() + 1);
    std::memcpy(to, s.c_str(), s.size() + 1);
    return u32(s.size());
}
static u32 win_GetCurrentDirectoryA(u32 size, char *to) { return copy_name("C:\\KOTOR", size, to); }
static u32 win_GetModuleFileNameA(u32, char *to, u32 size) { return copy_name("C:\\KOTOR\\swkotor.exe", size, to); }
static u32 win_GetFullPathNameA(const char *name, u32 size, char *to, u32 *last) {
    u32 n = copy_name(windows_name(name), size, to);
    if (last && n < size) { char *c = std::strrchr(to, '\\'); *last = c && c[1] ? low(c + 1) : 0; }
    return n;
}
static u32 win_GetDriveTypeA(const char *) { return 3; }
static u32 win_GetDiskFreeSpaceExA(const char *, u64 *mine, u64 *total, u64 *free_bytes) {
    // the program counts in 32 bits in places, so do not promise more than 100 GB
    std::error_code e;
    auto s = fs::space(root, e);
    u64 cap = 100ull << 30;
    if (mine) *mine = std::min<u64>(s.available, cap);
    if (total) *total = std::min<u64>(s.capacity, 2 * cap);
    if (free_bytes) *free_bytes = std::min<u64>(s.free, cap);
    return e ? 0 : 1;
}

// ---- Dates
struct SystemTime { u16 year, month, weekday, day, hour, minute, second, ms; };
static u64 now() { return EPOCH + u64(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count() / 100); }
static std::tm split(time_t t, bool local) {
    std::tm r{};
#ifdef _WIN32
    local ? localtime_s(&r, &t) : gmtime_s(&r, &t);
#else
    local ? localtime_r(&t, &r) : gmtime_r(&t, &r);
#endif
    return r;
}
static SystemTime system_time(u64 t, bool local) {
    std::tm m = split(time_t((t - EPOCH) / 10000000), local);
    return {u16(m.tm_year + 1900), u16(m.tm_mon + 1), u16(m.tm_wday), u16(m.tm_mday), u16(m.tm_hour), u16(m.tm_min), u16(m.tm_sec), u16(t / 10000 % 1000)};
}
static i32 offset_at(time_t t) {        // seconds east of Greenwich
    std::tm l = split(t, true), g = split(t, false);
    i32 days = l.tm_year != g.tm_year ? (l.tm_year > g.tm_year ? 1 : -1) : l.tm_yday - g.tm_yday;
    return ((days * 24 + l.tm_hour - g.tm_hour) * 60 + l.tm_min - g.tm_min) * 60;
}
static void win_GetLocalTime(SystemTime *t) { *t = system_time(now(), true); }
static void win_GetSystemTimeAsFileTime(u64 *t) { u64 v = now(); std::memcpy(t, &v, 8); }
static u32 win_FileTimeToLocalFileTime(const u64 *a, u64 *b) {
    u64 v; std::memcpy(&v, a, 8);
    v += int64_t(offset_at(time_t((v - EPOCH) / 10000000))) * 10000000; std::memcpy(b, &v, 8);
    return 1;
}
static u32 win_FileTimeToSystemTime(const u64 *a, SystemTime *t) { u64 v; std::memcpy(&v, a, 8); *t = system_time(v, false); return 1; }
static i32 win_CompareFileTime(const u64 *a, const u64 *b) { u64 x, y; std::memcpy(&x, a, 8); std::memcpy(&y, b, 8); return x < y ? -1 : x > y; }
static u32 win_GetTimeZoneInformation(u32 *t) { std::memset(t, 0, 172); t[0] = u32(-offset_at(time(nullptr)) / 60); return 0; }

static const Import list[] = {
    IMPORT(CreateFileA), IMPORT(ReadFile), IMPORT(WriteFile), IMPORT(SetFilePointer), IMPORT(SetEndOfFile), IMPORT(FlushFileBuffers),
    IMPORT(GetFileType), IMPORT(GetStdHandle), IMPORT(SetStdHandle), IMPORT(CloseHandle), IMPORT(DeleteFileA), IMPORT(MoveFileA),
    IMPORT(CopyFileA), IMPORT(CreateDirectoryA), IMPORT(RemoveDirectoryA), IMPORT(GetFileAttributesA), IMPORT(SetFileAttributesA),
    IMPORT(FindFirstFileA), IMPORT(FindNextFileA), IMPORT(FindClose), IMPORT(GetCurrentDirectoryA), IMPORT(GetModuleFileNameA),
    IMPORT(GetFullPathNameA), IMPORT(GetDriveTypeA), IMPORT(GetDiskFreeSpaceExA), IMPORT(GetLocalTime), IMPORT(GetSystemTimeAsFileTime),
    IMPORT(FileTimeToLocalFileTime), IMPORT(FileTimeToSystemTime), IMPORT(CompareFileTime), IMPORT(GetTimeZoneInformation),
};
static Table table(list, std::size(list));
