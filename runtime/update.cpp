#include "update.hpp"
#include "archive.hpp"
#include "launcher.hpp"
#include "version.hpp"
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <thread>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif
namespace fs = std::filesystem;

namespace {
constexpr const char *AGENT = "kotor-reforged", *PACKAGE = "KOTOR-Reforged";
std::string addresses() { const char *a = getenv("KOTOR_RELEASES"); return a ? a : "https://api.github.com/repos/napcos/Kotor-reforged/releases?per_page=30"; }
std::string offline(const std::string &why, const std::string &site = "GitHub") { return say("Non riesco a raggiungere ", "Cannot reach ") + site + say(". Controlla la connessione e riprova. (", ". Check your connection and try again. (") + why + ")"; }
}

// ---- What is at an https address
#ifdef _WIN32
// Where a site sends us (Wine does not give WINHTTP_OPTION_URL)
static void CALLBACK moved(HINTERNET, DWORD_PTR to, DWORD what, void *address, DWORD) {
    if (!to || what != WINHTTP_CALLBACK_STATUS_REDIRECT || !address) return;
    std::string &out = *reinterpret_cast<std::string *>(to);
    out.clear();
    for (const wchar_t *c = static_cast<const wchar_t *>(address); *c; c++) out += *c < 128 ? char(*c) : '_';
}
std::string https_get(const std::string &url, const Sink &sink, const Begin &begin, const char *site) {
    const std::wstring address(url.begin(), url.end());          // plain ASCII
    URL_COMPONENTS u{};
    wchar_t host[256] = {}, path[4096] = {};
    u.dwStructSize = sizeof u; u.lpszHostName = host; u.dwHostNameLength = 255; u.lpszUrlPath = path; u.dwUrlPathLength = 4095;
    if (!WinHttpCrackUrl(address.c_str(), 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) return offline("address", site);
    using Handle = std::unique_ptr<void, BOOL(WINAPI *)(HINTERNET)>;
    auto failed = [&] { return offline("Windows " + std::to_string(GetLastError()), site); };
    Handle session(WinHttpOpen(L"kotor-reforged", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0), WinHttpCloseHandle);
    if (!session) session.reset(WinHttpOpen(L"kotor-reforged", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) return failed();
    WinHttpSetTimeouts(session.get(), 15000, 15000, 30000, 30000);
    const Handle connection(WinHttpConnect(session.get(), host, u.nPort, 0), WinHttpCloseHandle);
    if (!connection) return failed();
    const Handle request(WinHttpOpenRequest(connection.get(), L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE), WinHttpCloseHandle);
    std::string from = url;
    if (request) WinHttpSetStatusCallback(request.get(), &moved, WINHTTP_CALLBACK_FLAG_REDIRECT, 0);
    if (!request || !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, reinterpret_cast<DWORD_PTR>(&from)) || !WinHttpReceiveResponse(request.get(), nullptr)) return failed();
    DWORD status = 0, size = sizeof status;
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) return failed();
    if (status != 200) return offline("HTTP " + std::to_string(status), site);
    if (begin) {
        auto text = [&](DWORD what) {
            wchar_t t[4096] = {}; DWORD bytes = sizeof t - 2;
            std::string out;
            if (WinHttpQueryHeaders(request.get(), what, WINHTTP_HEADER_NAME_BY_INDEX, t, &bytes, WINHTTP_NO_HEADER_INDEX)) for (const wchar_t *c = t; *c; c++) out += *c < 128 ? char(*c) : '_';
            return out;
        };
        if (!begin(std::strtoull(text(WINHTTP_QUERY_CONTENT_LENGTH).c_str(), nullptr, 10), from, text(WINHTTP_QUERY_CONTENT_TYPE))) return say("Annullato.", "Cancelled.");
    }
    std::vector<char> part(1 << 16);
    for (DWORD n;;) {
        if (!WinHttpReadData(request.get(), part.data(), DWORD(part.size()), &n)) return failed();
        if (!n) return "";
        if (!sink(part.data(), n)) return say("Annullato.", "Cancelled.");
    }
}
#else
// The libcurl of the system, looked for only now: the program starts without it too, and the certificates are those of the system.
// The numbers are part of its stable interface (curl/curl.h).
static size_t curl_part(char *data, size_t one, size_t count, void *sink) { return (*static_cast<const Sink *>(sink))(data, one * count) ? one * count : 0; }
std::string https_get(const std::string &url, const Sink &sink, const Begin &begin, const char *site) {
    static void *const library = [] { void *l = nullptr; for (const char *n : {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl-nss.so.4"}) if (!l) l = dlopen(n, RTLD_NOW | RTLD_LOCAL); return l; }();
    if (!library) return say("Per scaricare serve libcurl: installa il pacchetto curl (Arch) o libcurl4 (Ubuntu).", "Downloading needs libcurl: install the package curl (Arch) or libcurl4 (Ubuntu).");
    const auto init = reinterpret_cast<void *(*)()>(dlsym(library, "curl_easy_init"));
    const auto set = reinterpret_cast<int (*)(void *, int, ...)>(dlsym(library, "curl_easy_setopt"));
    const auto perform = reinterpret_cast<int (*)(void *)>(dlsym(library, "curl_easy_perform"));
    const auto info = reinterpret_cast<int (*)(void *, int, ...)>(dlsym(library, "curl_easy_getinfo"));
    const auto cleanup = reinterpret_cast<void (*)(void *)>(dlsym(library, "curl_easy_cleanup"));
    const auto words = reinterpret_cast<const char *(*)(int)>(dlsym(library, "curl_easy_strerror"));
    void *c = init && set && perform && info && cleanup && words ? init() : nullptr;
    if (!c) return offline("libcurl", site);
    enum { WRITE_DATA = 10001, URL = 10002, USER_AGENT = 10018, WRITE = 20011, SLOW_BELOW = 19, SLOW_SECONDS = 20, FAIL_ON_ERROR = 45, FOLLOW = 52, CONNECT_SECONDS = 78, NO_SIGNAL = 99, PROTOCOLS = 181, REDIRECTS = 182, HTTPS = 2, STATUS = 0x200002, LAST_URL = 0x100001, TYPE = 0x100012, LENGTH = 0x60000f };
    bool begun = false;
    const Sink part = [&](const char *d, size_t n) {
        if (begin && !std::exchange(begun, true)) {
            long long size = 0; const char *address = nullptr, *type = nullptr;
            info(c, LENGTH, &size); info(c, LAST_URL, &address); info(c, TYPE, &type);
            if (!begin(size > 0 ? u64(size) : 0, address ? address : "", type ? type : "")) return false;
        }
        return sink(d, n);
    };
    set(c, URL, url.c_str()); set(c, USER_AGENT, AGENT); set(c, WRITE, &curl_part); set(c, WRITE_DATA, &part);
    for (auto [option, value] : {std::pair{int(FAIL_ON_ERROR), 1L}, {FOLLOW, 1L}, {PROTOCOLS, long(HTTPS)}, {REDIRECTS, long(HTTPS)}, {CONNECT_SECONDS, 20L}, {SLOW_BELOW, 1L}, {SLOW_SECONDS, 30L}, {NO_SIGNAL, 1L}}) set(c, option, value);
    const int result = perform(c);
    long status = 0;
    info(c, STATUS, &status);
    cleanup(c);
    if (result == 23) return say("Annullato.", "Cancelled.");
    if (status >= 400) return offline("HTTP " + std::to_string(status), site);
    return result ? offline(words(result), site) : "";
}
#endif

namespace {
// ---- SHA-256
struct Sum {
    u32 h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    u8 rest[64]; size_t used = 0; u64 total = 0;
    void block(const u8 *p) {
        static const std::vector<u32> k = [] {      // the first bits of the cube roots of the first 64 primes
            std::vector<u32> v;
            for (u32 n = 2; v.size() < 64; n++) {
                bool prime = true;
                for (u32 d = 2; d * d <= n; d++) prime = prime && n % d;
                if (!prime) continue;
                u64 low_end = 0, high_end = u64(7) << 32;       // the root, with 32 bits after the point
                while (high_end - low_end > 1) { const u64 m = (low_end + high_end) / 2; if (__extension__ (unsigned __int128)m * m * m <= __extension__ (unsigned __int128)n << 96) low_end = m; else high_end = m; }
                v.push_back(u32(low_end));
            }
            return v;
        }();
        auto turn = [](u32 v, int n) { return v >> n | v << (32 - n); };
        u32 w[64], s[8];
        for (int i = 0; i < 16; i++) w[i] = u32(p[4 * i]) << 24 | u32(p[4 * i + 1]) << 16 | u32(p[4 * i + 2]) << 8 | p[4 * i + 3];
        for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
        std::copy(h, h + 8, s);
        for (int i = 0; i < 64; i++) {
            const u32 a = s[7] + (turn(s[4], 6) ^ turn(s[4], 11) ^ turn(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[size_t(i)] + w[i];
            const u32 b = (turn(s[0], 2) ^ turn(s[0], 13) ^ turn(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            for (int j = 7; j > 0; j--) s[j] = s[j - 1];
            s[4] += a; s[0] = a + b;
        }
        for (int i = 0; i < 8; i++) h[i] += s[i];
    }
    void add(const char *data, size_t n) { total += n; for (size_t i = 0; i < n; i++) { rest[used++] = u8(data[i]); if (used == 64) { block(rest); used = 0; } } }
    std::string end() {
        const u64 bits = total * 8;
        const char one = char(0x80), none = 0;
        add(&one, 1);
        while (used != 56) add(&none, 1);
        for (int i = 7; i >= 0; i--) { const char b = char(bits >> (8 * i)); add(&b, 1); }
        char text[65];
        for (int i = 0; i < 8; i++) snprintf(text + 8 * i, 9, "%08x", h[i]);
        return text;
    }
};

// ---- As much of JSON as the answer of GitHub needs
struct Value {
    std::string text; std::vector<Value> list; std::map<std::string, Value> members;
    const Value &operator[](const char *n) const { static const Value none; const auto i = members.find(n); return i == members.end() ? none : i->second; }
};
struct Json {
    const std::string &s; size_t i = 0; bool good = true;
    char next() { while (i < s.size() && std::strchr(" \t\r\n", s[i])) i++; return i < s.size() ? s[i] : '\0'; }
    bool take(char c) { if (next() != c || !c) return false; i++; return true; }
    u32 unit() { const std::string d = s.substr(std::min(i, s.size()), 4); i += 4; return u32(std::strtoul(d.c_str(), nullptr, 16)); }
    std::string string() {
        std::string out;
        if (!take('"')) good = false;
        while (good) {
            if (i >= s.size()) { good = false; break; }
            char c = s[i++];
            if (c == '"') break;
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) { good = false; break; }
            c = s[i++];
            if (c != 'u') { out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c; continue; }
            u32 v = unit();
            if (v >= 0xd800 && v < 0xdc00 && !s.compare(std::min(i, s.size()), 2, "\\u")) { i += 2; v = 0x10000 + ((v - 0xd800) << 10) + ((unit() - 0xdc00) & 0x3ff); }
            if (v < 0x80) { out += char(v); continue; }
            const int more = v < 0x800 ? 1 : v < 0x10000 ? 2 : 3;
            out += char((0xff00 >> (more + 1) & 0xff) | v >> 6 * more);
            for (int k = more; k--;) out += char(0x80 | (v >> 6 * k & 0x3f));
        }
        return out;
    }
    Value read(int depth = 0) {
        Value v;
        if (depth > 40) good = false;
        if (!good) return v;
        if (take('{')) { if (!take('}')) { do { std::string n = string(); if (!take(':')) good = false; v.members[n] = read(depth + 1); } while (good && take(',')); if (!take('}')) good = false; } }
        else if (take('[')) { if (!take(']')) { do v.list.push_back(read(depth + 1)); while (good && take(',')); if (!take(']')) good = false; } }
        else if (next() == '"') v.text = string();
        else { while (i < s.size() && (std::isalnum(u8(s[i])) || std::strchr("+-.", s[i]))) v.text += s[i++]; if (v.text.empty()) good = false; }
        return v;
    }
};

// ---- Versions such as v0.3 or "0.3 (build 2)"; empty for other names
std::vector<int> numbers(const std::string &v) {
    std::vector<int> out;
    size_t i = !v.empty() && (v[0] == 'v' || v[0] == 'V');
    int before = 0;                                                     // the 2 of 0.5.1 pre2
    while (i < v.size() && std::isdigit(u8(v[i]))) {
        size_t e = i;
        while (e < v.size() && std::isdigit(u8(v[e]))) e++;
        if (e - i > 6) return {};
        out.push_back(std::atoi(v.substr(i, e - i).c_str()));
        i = e + 1;
        if (e >= v.size() || v[e] != '.') {
            if (e + 4 < v.size() && (v[e] == ' ' || v[e] == '-') && !v.compare(e + 1, 3, "pre")) before = std::atoi(v.c_str() + e + 4);
            else if (e < v.size() && v[e] != ' ') return {};
            break;
        }
    }
    if (out.empty()) return out;
    out.resize(4);
    out.push_back(before ? 0 : 1);                                      // 0.5.1 is newer than its trials
    out.push_back(before);
    return out;
}
std::string mine() { const char *v = getenv("KOTOR_VERSION"); return v ? v : VERSION; }     // the variable is for tests

// The words of a line of Markdown, without the pictures that our letters lack
std::string plain(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        const u8 c = u8(s[i]);
        size_t e;
        if (c == '*' || c == '`') continue;
        if (c == '&' && !s.compare(i, 6, "&nbsp;")) { out += ' '; i += 5; continue; }
        if (c == '<' && (e = s.find('>', i)) != std::string::npos) { i = e; continue; }
        if (c == '!' && i + 1 < s.size() && s[i + 1] == '[' && (e = s.find(')', i)) != std::string::npos) { i = e; continue; }
        if (c == '[' && (e = s.find("](", i)) != std::string::npos) { out += plain(s.substr(i + 1, e - i - 1)); e = s.find(')', e); if (e == std::string::npos) break; i = e; continue; }
        if (c >= 0xf0) { i += 3; continue; }
        if (c >= 0xe2 && i + 2 < s.size()) { const u32 v = (c & 15u) << 12 | (u8(s[i + 1]) & 63u) << 6 | (u8(s[i + 2]) & 63u); if (!((v >= 0x2300 && v < 0x2c00) || v == 0x200d || v == 0xfe0f)) out.append(s, i, 3); i += 2; continue; }
        out += s[i];
    }
    const size_t from = out.find_first_not_of(" \t\r"), to = out.find_last_not_of(" \t\r");
    return from == std::string::npos ? "" : out.substr(from, to - from + 1);
}
// The part under a heading such as "New in 0.4"
void news_of(const std::string &text, std::vector<std::string> &news) {
    size_t level = 0;
    for (size_t i = 0; i < text.size();) {
        const size_t e = std::min(text.find('\n', i), text.size());
        const std::string line = text.substr(i, e - i);
        i = e + 1;
        const size_t marks = line.find_first_not_of('#');
        if (marks != std::string::npos && marks && line[marks] == ' ') {
            std::string h = plain(line.substr(marks));
            for (char &c : h) c = char(std::tolower(u8(c)));
            if (level && marks <= level) return;
            if (!level && (!h.compare(0, 6, "new in") || !h.compare(0, 6, "what's") || !h.compare(0, 5, "novit"))) level = marks;
            continue;
        }
        if (!level) continue;
        const bool point = line.size() > 1 && std::strchr("-*+", line[0]) && line[1] == ' ';
        const std::string words = plain(point ? line.substr(2) : line);
        if (!words.empty()) news.push_back((point ? "- " : "") + words);
    }
}

std::string package_file() {                    // what is replaced: the AppImage, or the program of the zip
#ifdef _WIN32
    std::error_code e;
    // The second one: an update that ended in the middle
    return fs::exists(program_place() + "converter/version", e) || fs::exists(program_place() + "update.old/converter/version", e) ? program_place() + "kotor-reforged.exe" : "";
#else
    const char *image = getenv("APPIMAGE"), *inside = getenv("APPDIR");         // they may also come from another AppImage that started this
    std::error_code e;
    if (!image || !inside || fs::weakly_canonical(program_place(), e).string().compare(0, std::strlen(inside), inside)) return "";
    return fs::canonical(image, e).string();
#endif
}
std::string cannot() { return say("Non riesco a sostituire il programma. Controlla di poter scrivere nella sua cartella.", "The program cannot be replaced. Check that its folder can be written."); }

#ifdef _WIN32
// The files in use can only change their names. So the old ones go to update.old, and the new ones take their places
fs::path old_place() { return program_place() + "update.old"; }
fs::path new_place() { return program_place() + "update.new"; }
void swap_back() {                              // the old files, which are in update.old, return
    std::error_code e;
    for (const fs::path &sub : {fs::path("reforged"), fs::path()}) {
        std::vector<fs::path> names;
        for (auto i = fs::directory_iterator(old_place() / sub, e); !e && i != fs::directory_iterator(); i.increment(e)) names.push_back(sub / i->path().filename());
        for (const fs::path &n : names) {
            if (n == "reforged") { fs::remove(old_place() / n, e); continue; }
            const fs::path now = fs::path(program_place()) / n, away = new_place() / ("taken-back-" + n.filename().string());
            fs::create_directories(new_place(), e);
            if (fs::exists(now, e)) fs::rename(now, away, e);
            fs::rename(old_place() / n, now, e);
        }
    }
    fs::remove(old_place(), e);
    fs::remove_all(new_place(), e);
}
bool swap() {
    std::error_code e;
    const fs::path fresh = new_place() / PACKAGE, here = program_place();
    fs::create_directories(old_place() / "reforged", e); fs::create_directories(here / "reforged", e);
    std::vector<fs::path> names;                // `reforged` may hold files of the player: only ours change. The program is the last one
    for (auto i = fs::directory_iterator(fresh / "reforged", e); !e && i != fs::directory_iterator(); i.increment(e)) names.push_back(fs::path("reforged") / i->path().filename());
    for (auto i = fs::directory_iterator(fresh, e); !e && i != fs::directory_iterator(); i.increment(e)) if (i->path().filename() != "reforged" && i->path().filename() != "kotor-reforged.exe") names.push_back(i->path().filename());
    names.push_back("kotor-reforged.exe");
    for (const fs::path &n : names) {
        if (fs::exists(here / n, e)) { fs::rename(here / n, old_place() / n, e); if (e) return false; }
        fs::rename(fresh / n, here / n, e);
        if (e) return false;
    }
    fs::remove_all(new_place(), e);
    return true;
}
#endif
}

bool update_allowed() { const char *other = SDL_getenv("RECOMPLAUNCHER_DATA"); return !other || !*other; }
bool update_can_install() {
    const std::string p = package_file();
    if (p.empty()) return false;
    const std::string name = p + ".try";
    FILE *f = fopen(name.c_str(), "wb");
    if (!f) return false;
    fclose(f);
    remove(name.c_str());
    return true;
}

std::string update_look(Release &found, const std::atomic<bool> &cancel) {
    std::string text;
    found = {};
    if (const std::string wrong = https_get(addresses(), [&](const char *d, size_t n) { text.append(d, n); return !cancel && text.size() < (16u << 20); }); !wrong.empty()) return wrong;
    Json json{text};
    const Value all = json.read();
    if (!json.good) return offline("JSON");
#ifdef _WIN32
    const std::string wanted = "-windows-x64.zip";
#else
    const std::string wanted = "-linux-x64.appimage";
#endif
    std::vector<std::pair<std::vector<int>, const Value *>> newer;
    for (const Value &r : all.list) {
        const auto n = numbers(r["tag_name"].text);
        if (r["draft"].text == "false" && r["prerelease"].text == "false" && !n.empty() && n > numbers(mine())) newer.push_back({n, &r});
    }
    std::sort(newer.begin(), newer.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    for (const auto &[n, r] : newer) {
        if (found.version.empty()) for (const Value &a : (*r)["assets"].list) {
            std::string name = a["name"].text;
            for (char &c : name) c = char(std::tolower(u8(c)));
            if (name.size() < wanted.size() || name.compare(name.size() - wanted.size(), wanted.size(), wanted) || a["state"].text != "uploaded") continue;
            const std::string tag = (*r)["tag_name"].text, digest = a["digest"].text;
            found = {tag[0] == 'v' ? tag.substr(1) : tag, a["browser_download_url"].text, digest.compare(0, 7, "sha256:") ? "" : digest.substr(7), (*r)["html_url"].text, std::strtoull(a["size"].text.c_str(), nullptr, 10), {}};
            break;
        }
        if (!found.version.empty()) news_of((*r)["body"].text, found.news);
    }
    return "";
}

std::string update_install(const Release &r, const std::function<void(int)> &percent, const std::atomic<bool> &cancel) {
    const std::string package = package_file(), damaged = say("Il file scaricato non è completo. Riprova.", "The downloaded file is incomplete. Try again.");
    if (package.empty()) return cannot();
    std::error_code e;
#ifdef _WIN32
    const std::string file = program_place() + "update.zip";
#else
    const std::string file = package + ".new";
#endif
    FILE *f = fopen(file.c_str(), "wb");
    if (!f) return cannot();
    Sum sum; bool full = false;
    std::string wrong = https_get(r.file, [&](const char *d, size_t n) {
        sum.add(d, n);
        full = full || fwrite(d, 1, n, f) != n;
        percent(r.size ? int(std::min<u64>(sum.total * 100 / r.size, 100)) : 0);
        return !cancel && !full && sum.total <= r.size;
    });
    full = fclose(f) || full;
    if (full) wrong = cannot();
    else if (wrong.empty() && (sum.total != r.size || (!r.sum.empty() && sum.end() != r.sum))) wrong = damaged;
#ifdef _WIN32
    if (wrong.empty()) {
        std::vector<Packed> files;
        fs::remove_all(new_place(), e); fs::remove_all(old_place(), e);
        const std::string start = std::string(PACKAGE) + "/";
        bool program = false;
        if ((wrong = archive_list(file, files)).empty()) {
            for (const Packed &p : files) {
                program = program || p.name == start + "kotor-reforged.exe";
                if (p.name.compare(0, start.size(), start) || p.name.find("..") != std::string::npos || p.name.find(':') != std::string::npos) wrong = damaged;
            }
            if (!program) wrong = damaged;
        }
        if (wrong.empty()) wrong = archive_extract(file, [&](size_t i) { const fs::path to = new_place() / files[i].name; fs::create_directories(to.parent_path(), e); return to.string(); }, [](u64) {}, cancel);
        if (wrong.empty() && !swap()) { swap_back(); wrong = cannot(); }
        if (!wrong.empty()) fs::remove_all(new_place(), e);
    }
    fs::remove(file, e);
#else
    if (wrong.empty()) {
        char start[4] = {};
        if (FILE *g = fopen(file.c_str(), "rb")) { if (fread(start, 1, 4, g) != 4) start[0] = 0; fclose(g); }
        if (std::memcmp(start, "\x7f" "ELF", 4)) wrong = damaged;
    }
    if (wrong.empty()) {
        fs::permissions(file, fs::status(package, e).permissions() | fs::perms::owner_exec, e);
        fs::remove(package + ".old", e);
        fs::create_hard_link(package, package + ".old", e);     // so that there is a program at every moment
        if (e) fs::copy_file(package, package + ".old", e);
        if (!e) fs::rename(file, package, e);
        if (e) wrong = cannot();
    }
    if (!wrong.empty()) fs::remove(file, e);
#endif
    return wrong;
}

bool update_restart() {
    const std::string package = package_file();
#ifdef _WIN32
    std::string command = quoted(package);
    STARTUPINFOA i{};
    i.cb = sizeof i;
    PROCESS_INFORMATION p{};
    if (CreateProcessA(package.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, program_place().c_str(), &i, &p)) { AllowSetForegroundWindow(p.dwProcessId); CloseHandle(p.hProcess); CloseHandle(p.hThread); return true; }
    swap_back();
#else
    char *list[] = {const_cast<char *>(package.c_str()), nullptr};
    execv(package.c_str(), list);
    std::error_code e;
    fs::rename(package + ".old", package, e);
#endif
    return false;
}

void update_clean() {
    const std::string package = package_file();
    if (package.empty()) return;
#ifdef _WIN32
    std::error_code e;
    static const fs::path done = program_place() + "update.done";
    fs::remove_all(done, e);
    if (!fs::exists(old_place(), e)) { fs::remove_all(new_place(), e); return; }
    if (!fs::exists(old_place() / "kotor-reforged.exe", e)) { swap_back(); return; }     // it ended in the middle
    // The old program may still be closing. With another name, so that half of them are not taken for an update that ended in the middle
    std::thread([] { std::error_code f; for (int i = 0; i < 20; i++) { fs::rename(old_place(), done, f); if (!f) { fs::remove_all(done, f); break; } SDL_Delay(500); } }).detach();
#else
    remove((package + ".old").c_str()); remove((package + ".new").c_str());
#endif
}
