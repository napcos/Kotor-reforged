// The files of a mod are either in `override` or in kotor-reforged-mods/<id>, never in both: turning a mod on or off only
// moves them. When more mods have the same file, the last one installed has it in `override` and the others keep it at home.
// A file of the player that a mod takes the place of waits in kotor-reforged-mods/before.
// Where each file is says it all, so that nothing is lost if the program ends in the middle: the next change goes on from there.
#include "mods.hpp"
#include "launcher.hpp"
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
namespace fs = std::filesystem;

const std::vector<KnownMod> known_mods = {
    {"hires-textures-4x", "HiRes Textures 4x", "Texture con quattro volte la risoluzione. Da ModDB", "Textures at four times the resolution. From ModDB",
     "https://www.moddb.com/mods/hires-texture-pack/addons/swkotor-hires-textures-4x",
     "https://www.moddb.com/downloads/mirror/320516/135/5f0fced4a261bb223735cd8be3a4fe32?referer=https%3A%2F%2Fwww.moddb.com%2Fmods%2Fhires-texture-pack",
     "https://www.moddb.com/downloads/start/320516/all?referer=https%3A%2F%2Fwww.moddb.com%2Fmods%2Fhires-texture-pack",
     [](const std::string &n) { auto has = [&](const char *w) { return n.find(w) != std::string::npos; }; return (has("4x") || has("x4")) && (has("hires") || has("highres") || has("texture") || has("kotor")); }},
};

namespace {
std::string lower(std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
std::string ending(const std::string &name) { const size_t dot = name.rfind('.'); return dot == std::string::npos ? "" : lower(name.substr(dot + 1)); }
fs::path store(const std::string &game) { return fs::path(game) / "kotor-reforged-mods"; }
fs::path override_of(const std::string &game) {
    std::error_code e;
    for (auto i = fs::directory_iterator(game, e); !e && i != fs::directory_iterator(); i.increment(e)) if (lower(i->path().filename().string()) == "override") return i->path();
    return fs::path(game) / "override";
}
// The game takes only one of a .tpc and a .tga of the same name, so they are one thing here
std::string key_of(const std::string &file) { const std::string n = lower(file); return ending(n) == "tpc" ? n.substr(0, n.size() - 3) + "tga" : n; }

using Files = std::map<std::string, std::map<std::string, fs::path>>;     // key, name in lower case, file
Files files_in(const fs::path &folder) {
    Files all; std::error_code e;
    for (auto i = fs::directory_iterator(folder, e); !e && i != fs::directory_iterator(); i.increment(e)) {
        std::error_code f;
        if (!i->is_regular_file(f)) continue;
        const std::string n = i->path().filename().string();
        all[key_of(n)][lower(n)] = i->path();
    }
    return all;
}
bool move_file(const fs::path &from, const fs::path &to) {
    std::error_code e;
    fs::rename(from, to, e);
    if (!e) return true;
    fs::path half = to; half += ".half";            // another disk
    fs::copy_file(from, half, fs::copy_options::overwrite_existing, e);
    if (!e) fs::rename(half, to, e);
    if (e) { std::error_code f; fs::remove(half, f); return false; }
    return fs::remove(from, e);
}
bool write(const std::string &game, const Mod &m) {
    const std::string path = (store(game) / (m.id + ".txt")).string(), fresh = path + ".new";
    FILE *f = fopen(fresh.c_str(), "w");
    if (!f) return false;
    fprintf(f, "name=%s\non=%d\norder=%d\n", m.name.c_str(), int(m.on), m.order);
    for (const std::string &n : m.files) fprintf(f, "file=%s\n", n.c_str());
    bool good = !ferror(f);
    good = !fclose(f) && good;
    std::error_code e;
    if (good) fs::rename(fresh, path, e);
    return good && !e;
}
bool good_id(const std::string &id) { return !id.empty() && id != "before" && id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_") == std::string::npos; }

// Puts each file where it belongs
bool settle(const std::string &game) {
    std::error_code e;
    const fs::path place = override_of(game), before = store(game) / "before";
    fs::create_directories(place, e); fs::create_directories(before, e);
    std::vector<Mod> mods = mods_list(game);
    std::map<std::string, Files> home;
    std::set<std::string> keys;
    for (const Mod &m : mods) { fs::create_directories(store(game) / m.id, e); home[m.id] = files_in(store(game) / m.id); for (const std::string &n : m.files) keys.insert(key_of(n)); }
    Files here = files_in(place), kept = files_in(before);
    for (const auto &[k, f] : kept) keys.insert(k);
    std::map<std::string, std::vector<std::pair<const Mod *, std::string>>> wanted;     // key: the mods that have it, the oldest first
    for (const Mod &m : mods) for (const std::string &n : m.files) wanted[key_of(n)].push_back({&m, lower(n)});
    bool good = true;
    for (const std::string &k : keys) {
        auto &now = here[k];
        const Mod *owner = nullptr;
        for (const auto &[m, n] : wanted[k]) if (m->on) owner = m;
        // Files that are not at home are the ones in `override`
        std::set<std::string> of_owner;
        bool clear = true;
        for (auto i = wanted[k].rbegin(); i != wanted[k].rend(); ++i) {
            const auto &[m, n] = *i;
            auto &at_home = home[m->id][k];
            if (at_home.count(n) || !now.count(n) || of_owner.count(n)) continue;
            if (m == owner) { of_owner.insert(n); continue; }
            const fs::path to = store(game) / m->id / now[n].filename();
            if (!move_file(now[n], to)) { clear = false; continue; }
            at_home[n] = to; now.erase(n);
        }
        if (owner) {
            for (auto i = now.begin(); i != now.end();) {           // what is left is of the player
                if (of_owner.count(i->first)) { ++i; continue; }
                const fs::path to = before / i->second.filename();
                if (fs::exists(to, e)) { fs::path older = to; older += ".old"; fs::rename(to, older, e); }
                if (!move_file(i->second, to)) { clear = false; ++i; continue; }
                i = now.erase(i);
            }
            if (clear) for (const auto &[n, f] : home[owner->id][k]) if (!now.count(n)) clear = move_file(f, place / f.filename()) && clear;
        } else if (now.empty()) for (const auto &[n, f] : kept[k]) clear = move_file(f, place / f.filename()) && clear;
        good = good && clear;
    }
    fs::remove(before, e);          // only when it is empty
    return good;
}
std::string cannot() { return say("Non riesco a spostare tutti i file nella cartella override del gioco. Controlla di poterci scrivere e riprova.", "Some files could not be moved in the override folder of the game. Check that you can write there and try again."); }
}

std::vector<Mod> mods_list(const std::string &game) {
    std::vector<Mod> all; std::error_code e;
    for (auto i = fs::directory_iterator(store(game), e); !e && i != fs::directory_iterator(); i.increment(e)) {
        if (i->path().extension() != ".txt") continue;
        Mod m; m.id = i->path().stem().string();
        FILE *f = good_id(m.id) ? fopen(i->path().string().c_str(), "r") : nullptr;
        if (!f) continue;
        char line[1024];
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            const std::string l = line;
            if (!l.compare(0, 5, "name=")) m.name = l.substr(5);
            else if (!l.compare(0, 3, "on=")) m.on = l == "on=1";
            else if (!l.compare(0, 6, "order=")) m.order = std::atoi(l.c_str() + 6);
            else if (!l.compare(0, 5, "file=") && l.find_first_of("/\\:", 5) == std::string::npos) m.files.push_back(l.substr(5));
        }
        fclose(f);
        all.push_back(m);
    }
    std::sort(all.begin(), all.end(), [](const Mod &a, const Mod &b) { return a.order != b.order ? a.order < b.order : a.id < b.id; });
    return all;
}

ModContent mod_look(const std::string &archive) {
    ModContent c; std::vector<Packed> files;
    if (!(c.wrong = archive_list(archive, files)).empty()) return c;
    static const std::set<std::string> known = {"tga", "tpc", "txi", "dds", "mdl", "mdx", "wok", "dwk", "pwk", "2da", "gui", "ncs", "nss", "dlg", "utc", "uti", "utp", "utd", "ute", "utm", "uts", "utt", "utw", "are", "git", "ifo", "jrl", "fac", "itp", "gff",
                                                "lyt", "vis", "pth", "ssf", "lip", "ltr", "wav", "bic", "btc", "bti", "cur", "bmp", "plt", "pal"};
    static const std::set<std::string> elsewhere = {"modules", "movies", "lips", "rims", "data", "texturepacks", "streammusic", "streamsounds", "streamwaves", "streamvoice", "saves"};
    struct Found { size_t i; std::string root, folder; size_t depth; };
    std::vector<Found> all; bool any_override = false, patcher = false;
    for (size_t i = 0; i < files.size(); i++) {
        const std::string &path = files[i].name;
        const size_t cut = path.rfind('/');
        const std::string name = path.substr(cut == std::string::npos ? 0 : cut + 1), folder = cut == std::string::npos ? "" : path.substr(0, cut), end = ending(name);
        c.names.push_back(name);
        std::string root; bool other = false, patch = false; size_t depth = 0;
        for (size_t at = 0; at < folder.size();) {
            const size_t next = std::min(folder.find('/', at), folder.size());
            const std::string part = lower(folder.substr(at, next - at));
            depth++;
            if (part == "override") root = folder.substr(0, next);
            patch = patch || part == "tslpatchdata" || part == "__macosx";
            other = other || (elsewhere.count(part) && root.empty());
            patcher = patcher || part == "tslpatchdata";
            at = next + 1;
        }
        if (patch) continue;
        if (other || end == "mod" || end == "rim" || end == "erf" || end == "tlk" || end == "bik") { c.left_out++; continue; }
        // The names of the game have 16 letters at most
        const size_t length = name.size() - end.size() - 1;
        if (!known.count(end) || length < 1 || length > 16 || name.substr(0, length).find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos) continue;
        any_override = any_override || !root.empty();
        all.push_back({i, root, folder, depth});
    }
    if (any_override) all.erase(std::remove_if(all.begin(), all.end(), [](const Found &f) { return f.root.empty(); }), all.end());
    if (all.empty()) {
        c.wrong = patcher ? say("Questa mod ha un suo programma di installazione (TSLPatcher): i suoi file non basta copiarli in override.", "This mod has its own installer (TSLPatcher): copying its files to override is not enough.")
                          : say("In questo file non c'è niente per la cartella override del gioco.", "This file holds nothing for the override folder of the game.");
        return c;
    }
    std::set<std::string> roots;
    for (Found &f : all) { if (!any_override) f.root = f.folder; roots.insert(f.root); }
    std::stable_sort(all.begin(), all.end(), [](const Found &a, const Found &b) { return a.depth < b.depth; });
    auto take = [&](const std::string *root) {
        ModContent::Choice choice; std::set<std::string> names; bool twice = false;
        for (const Found &f : all) {
            if (root && f.root != *root) continue;
            if (!names.insert(lower(c.names[f.i])).second) { twice = true; continue; }
            choice.files.push_back(f.i); choice.size += files[f.i].size;
        }
        if (root) choice.folder = root->empty() ? "/" : *root;
        c.choices.push_back(choice);
        return twice;
    };
    if (take(nullptr) && roots.size() > 1) { c.choices.clear(); for (const std::string &r : roots) take(&r); }
    return c;
}

std::string mod_id(const std::string &archive) {
    std::string id;
    for (char ch : lower(fs::path(archive).stem().string())) if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) id += ch; else if (!id.empty() && id.back() != '-') id += '-';
    return "my-" + id.substr(0, 60);
}

std::string mod_install(const std::string &game, const std::string &archive, const ModContent &content, size_t choice, const std::string &id, const std::string &name, const std::function<void(int)> &percent, const std::atomic<bool> &cancel) {
    if (choice >= content.choices.size() || !good_id(id)) return "?";
    const ModContent::Choice &c = content.choices[choice];
    std::error_code e;
    const fs::path fresh = store(game) / (id + ".new"), home = store(game) / id;
    fs::remove_all(fresh, e);
    fs::create_directories(fresh, e);
    if (!fs::is_directory(fresh, e)) return say("Non riesco a scrivere nella cartella del gioco.", "The game folder cannot be written.");
    if (const auto space = fs::space(fresh, e); !e && space.available < c.size + (64u << 20)) {
        fs::remove_all(fresh, e);
        return say("Sul disco del gioco servono ", "The disk of the game needs ") + std::to_string((c.size >> 20) + 64) + say(" MB liberi, ce ne sono ", " MB free, there are ") + std::to_string(space.available >> 20) + ".";
    }
    const std::set<size_t> wanted(c.files.begin(), c.files.end());
    std::string wrong = archive_extract(archive, [&](size_t i) { return wanted.count(i) ? (fresh / content.names[i]).string() : ""; },
                                        [&](u64 n) { percent(c.size ? int(std::min<u64>(n * 100 / c.size, 100)) : 100); }, cancel);
    if (!wrong.empty()) { fs::remove_all(fresh, e); return wrong; }
    // Only now the one of before goes away
    int order = 1;
    for (const Mod &m : mods_list(game)) if (m.id != id) order = std::max(order, m.order + 1); else if (!(wrong = mod_remove(game, id)).empty()) { fs::remove_all(fresh, e); return wrong; }
    fs::remove_all(home, e);
    fs::rename(fresh, home, e);
    Mod m{id, name, true, order, {}};
    for (size_t i : c.files) m.files.push_back(content.names[i]);
    if (e || !write(game, m)) { fs::remove_all(fresh, e); return cannot(); }
    return settle(game) ? "" : cannot();
}
std::string mod_turn(const std::string &game, const std::string &id, bool on) {
    for (Mod &m : mods_list(game)) if (m.id == id) { m.on = on; return write(game, m) && settle(game) ? "" : cannot(); }
    return cannot();
}
std::string mod_remove(const std::string &game, const std::string &id) {
    if (const std::string wrong = mod_turn(game, id, false); !wrong.empty()) return wrong;
    std::error_code e;
    fs::remove(store(game) / (id + ".txt"), e);
    if (!e) fs::remove_all(store(game) / id, e);
    if (e) return cannot();
    fs::remove(store(game), e);     // only when it is empty
    return "";
}
