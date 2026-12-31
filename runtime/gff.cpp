#include "gff.hpp"
#include "files.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>

namespace {
u32 word(const std::string &d, size_t p) { u32 v = 0; if (p + 4 <= d.size()) std::memcpy(&v, d.data() + p, 4); return v; }
void put(std::string &d, u32 v) { d.append(reinterpret_cast<const char *>(&v), 4); }
enum { WORD8 = 6, SIGNED8, FLOAT, DOUBLE, STRING, RESOURCE, LOCAL, BYTES, STRUCT, LIST, TURN, VECTOR };
bool inside(u32 type) { return type < WORD8 || type == FLOAT; }         // the value itself is in the field

struct Reader {
    const std::string &d; u32 h[12]; int left = 100000;
    bool good(u64 p, u64 n) const { return p + n <= d.size(); }
    bool one(u32 n, gff::Struct &s) {
        const u64 p = u64(h[0]) + 12ull * n;
        if (!good(p, 12) || !left--) return false;
        s.type = word(d, p);
        const u32 at_ = word(d, p + 4), count = word(d, p + 8);
        if (count > 4096) return false;
        for (u32 i = 0; i < count; i++) {
            const u32 f = count == 1 ? at_ : word(d, u64(h[8]) + at_ + 4 * i);
            const u64 q = u64(h[2]) + 12ull * f;
            if (!good(q, 12)) return false;
            gff::Field x; x.type = word(d, q);
            const u64 l = u64(h[4]) + 16ull * word(d, q + 4);
            if (!good(l, 16)) return false;
            x.name.assign(d, l, 16); x.name.resize(std::strlen(x.name.c_str()));
            const u32 v = word(d, q + 8); const u64 b = u64(h[6]) + v;
            if (inside(x.type)) x.data = d.substr(q + 8, 4);
            else if (x.type == STRUCT) { x.list.emplace_back(); if (!one(v, x.list[0])) return false; }
            else if (x.type == LIST) {
                const u64 r = u64(h[10]) + v; const u32 many = word(d, r);
                if (many > 65536 || !good(r, 4 + 4ull * many)) return false;
                x.list.resize(many);
                for (u32 j = 0; j < many; j++) if (!one(word(d, r + 4 + 4 * j), x.list[j])) return false;
            } else {
                if (!good(b, 1)) return false;
                const u64 n = x.type == RESOURCE ? 1 + u64(u8(d[b])) : x.type == TURN ? 16 : x.type == VECTOR ? 12 : x.type == STRING || x.type == LOCAL || x.type == BYTES ? 4 + u64(word(d, b)) : 8;
                if (!good(b, n)) return false;
                x.data = d.substr(b, n);
            }
            s.fields.push_back(std::move(x));
        }
        return true;
    }
};
struct Writer {
    std::string structs, fields, labels, data, places, lists; std::map<std::string, u32> names; u32 count = 0;
    u32 one(const gff::Struct &s) {
        const u32 n = count++;
        structs.resize(structs.size() + 12);
        std::vector<u32> own;
        for (const gff::Field &f : s.fields) {
            u32 v = 0;
            if (inside(f.type)) v = word(f.data, 0);
            else if (f.type == STRUCT) v = one(f.list[0]);
            else if (f.type == LIST) {
                std::vector<u32> all;
                for (const gff::Struct &i : f.list) all.push_back(one(i));
                v = u32(lists.size()); put(lists, u32(all.size())); for (u32 i : all) put(lists, i);
            } else { v = u32(data.size()); data += f.data; }
            const auto [i, fresh] = names.emplace(f.name, u32(names.size()));
            if (fresh) { std::string l = f.name; l.resize(16); labels += l; }
            own.push_back(u32(fields.size() / 12));
            put(fields, f.type); put(fields, i->second); put(fields, v);
        }
        u32 where = own.empty() ? 0xffffffff : own[0];
        if (own.size() > 1) { where = u32(places.size()); for (u32 i : own) put(places, i); }
        const u32 r[3] = {s.type, where, u32(own.size())};
        std::memcpy(&structs[12 * n], r, 12);
        return n;
    }
};
std::string whole(const std::string &path) {
    std::string s;
    if (FILE *f = fopen(path.c_str(), "rb")) { char b[65536]; for (size_t n; (n = fread(b, 1, sizeof b, f)) > 0;) s.append(b, n); fclose(f); }
    return s;
}
std::string name_at(const std::string &d, size_t p) { std::string s = p + 16 <= d.size() ? d.substr(p, 16) : ""; s.resize(std::strlen(s.c_str())); for (char &c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
}

namespace gff {
Field *Struct::find(const char *name) { for (Field &f : fields) if (f.name == name) return &f; return nullptr; }
Field &Struct::get(const char *name, u32 type_) { if (Field *f = find(name)) return *f; Field f; f.name = name; f.type = type_; fields.push_back(f); return fields.back(); }
Struct *Struct::part(const char *name) { Field *f = find(name); return f && f->type == STRUCT ? &f->list[0] : nullptr; }
void Struct::number(const char *name, i32 v) { get(name, 5).data.assign(reinterpret_cast<const char *>(&v), 4); }
i32 Struct::number(const char *name) const { const Field *f = const_cast<Struct *>(this)->find(name); return f && f->data.size() >= 4 ? i32(word(f->data, 0)) : 0; }
void Struct::real(const char *name, float v) { get(name, FLOAT).data.assign(reinterpret_cast<const char *>(&v), 4); }
void Struct::resource(const char *name, const std::string &v) { get(name, RESOURCE).data = std::string(1, char(v.size())) + v; }
std::string Struct::text(const char *name) const { const Field *f = const_cast<Struct *>(this)->find(name); return !f ? "" : f->type == STRING ? f->data.substr(4) : f->type == RESOURCE ? f->data.substr(1) : ""; }
void Struct::text(const char *name, const std::string &v) { std::string d; put(d, u32(v.size())); get(name, STRING).data = d + v; }
void Struct::color(const char *name, float r, float g, float b) { const float c[3] = {r, g, b}; get(name, VECTOR).data.assign(reinterpret_cast<const char *>(c), 12); }
bool Struct::color(const char *name, float (&c)[3]) const { const Field *f = const_cast<Struct *>(this)->find(name); if (!f || f->type != VECTOR) return false; std::memcpy(c, f->data.data(), 12); return true; }

bool read(const std::string &d, Struct &top) {
    if (d.size() < 56 || d.compare(4, 4, "V3.2")) return false;
    Reader r{d, {}};
    for (int i = 0; i < 12; i++) r.h[i] = word(d, 8 + 4 * size_t(i));
    return r.one(0, top);
}
std::string write(const char *kind, const Struct &top) {
    Writer w; w.one(top);
    std::string out = std::string(kind, 4) + "V3.2"; u32 p = 56;
    const struct { const std::string *part; u32 size; } parts[] = {{&w.structs, 12}, {&w.fields, 12}, {&w.labels, 16}, {&w.data, 1}, {&w.places, 1}, {&w.lists, 1}};
    for (const auto &i : parts) { put(out, p); put(out, u32(i.part->size()) / i.size); p += u32(i.part->size()); }
    for (const auto &i : parts) out += *i.part;
    return out;
}
}

std::vector<std::pair<std::string, std::string>> game_files(u32 type) {
    std::map<std::string, std::string> found;
    const std::string key = whole(host_path(".\\chitin.key"));
    const u32 files = word(key, 8), count = word(key, 12), file_table = word(key, 16), table = word(key, 20);
    for (u32 i = 0; i < count && table + 22ull * (i + 1) <= key.size(); i++) {
        const size_t p = table + 22ull * i;
        if ((word(key, p + 16) & 0xffff) != type) continue;
        const u32 id = word(key, p + 18), archive = id >> 20, n = id & 0xfffff;
        if (archive >= files) continue;
        const size_t q = file_table + 12ull * archive;
        const std::string path = host_path((".\\" + key.substr(word(key, q + 4), word(key, q + 8) & 0xffff)).c_str());
        FILE *f = fopen(path.c_str(), "rb");
        if (!f) continue;
        u32 h[5], e[4];
        if (fread(h, 4, 5, f) == 5 && !fseek(f, long(h[4] + 16 * n), SEEK_SET) && fread(e, 4, 4, f) == 4 && e[2] < 1 << 24 && !fseek(f, long(e[1]), SEEK_SET)) {
            std::string d(e[2], 0);
            if (fread(d.data(), 1, d.size(), f) == d.size()) found[name_at(key, p)] = d;
        }
        fclose(f);
    }
    const std::string patch = whole(host_path(".\\patch.erf"));     // newer ones
    const u32 many = word(patch, 16), names = word(patch, 24), places = word(patch, 28);
    for (u32 i = 0; i < many && names + 24ull * (i + 1) <= patch.size(); i++) {
        if ((word(patch, names + 24ull * i + 20) & 0xffff) != type) continue;
        const u32 at_ = word(patch, places + 8ull * i), size = word(patch, places + 8ull * i + 4);
        if (u64(at_) + size <= patch.size()) found[name_at(patch, names + 24ull * i)] = patch.substr(at_, size);
    }
    return {found.begin(), found.end()};
}

// Where each file is: what comes later in the search wins
std::string game_file(const std::string &name, u32 type) {
    struct Spot { std::string path; u64 at; u32 size; };        // size 0: the archive says it
    static const std::map<std::pair<std::string, u32>, Spot> all = [] {
        std::map<std::pair<std::string, u32>, Spot> m;
        const std::string key = whole(host_path(".\\chitin.key"));
        const u32 files = word(key, 8), count = word(key, 12), file_table = word(key, 16), table = word(key, 20);
        std::vector<std::string> paths;
        for (u32 i = 0; i < files && file_table + 12ull * (i + 1) <= key.size(); i++) paths.push_back(host_path((".\\" + key.substr(std::min<size_t>(word(key, file_table + 12ull * i + 4), key.size()), word(key, file_table + 12ull * i + 8) & 0xffff)).c_str()));
        for (u32 i = 0; i < count && table + 22ull * (i + 1) <= key.size(); i++) {
            const size_t p = table + 22ull * i; const u32 id = word(key, p + 18);
            if (id >> 20 < paths.size()) m[{name_at(key, p), word(key, p + 16) & 0xffff}] = {paths[id >> 20], id & 0xfffff, 0};
        }
        for (const char *pack : {".\\TexturePacks\\swpc_tex_tpa.erf", ".\\patch.erf"}) {
            const std::string path = host_path(pack);
            FILE *f = fopen(path.c_str(), "rb");
            if (!f) continue;
            std::string h(160, 0);
            if (fread(h.data(), 1, h.size(), f) == h.size()) {
                const u32 many = std::min(word(h, 16), 100000u), names = word(h, 24), places = word(h, 28);
                std::string a(24ull * many, 0), b(8ull * many, 0);
                if (!fseek(f, long(names), SEEK_SET) && fread(a.data(), 1, a.size(), f) == a.size() && !fseek(f, long(places), SEEK_SET) && fread(b.data(), 1, b.size(), f) == b.size())
                    for (u32 i = 0; i < many; i++) if (const u32 size = word(b, 8ull * i + 4)) m[{name_at(a, 24ull * i), word(a, 24ull * i + 20) & 0xffff}] = {path, word(b, 8ull * i), size};
            }
            fclose(f);
        }
        std::error_code e;
        for (const auto &f : std::filesystem::directory_iterator(host_path(".\\override"), e)) {
            std::string n = f.path().filename().string(), end;
            for (char &c : n) if (c >= 'A' && c <= 'Z') c = char(c + 32);
            if (const size_t dot = n.rfind('.'); dot != std::string::npos) { end = n.substr(dot + 1); n.resize(dot); }
            for (const auto &[ending, t] : {std::pair<const char *, u32>{"mdl", 2002}, {"mdx", 3008}, {"tpc", 3007}, {"tga", 3}, {"2da", 2017}}) if (end == ending) { std::error_code no; if (const auto size = f.file_size(no); !no && size && size < 1u << 28) m[{n, t}] = {f.path().string(), 0, u32(size)}; }
        }
        return m;
    }();
    const auto i = all.find({name, type});
    if (i == all.end()) return "";
    Spot s = i->second; std::string d;
    FILE *f = fopen(s.path.c_str(), "rb");
    if (!f) return "";
    if (!s.size) { u32 h[5], e[4]; if (fread(h, 4, 5, f) == 5 && !fseek(f, long(h[4] + 16 * s.at), SEEK_SET) && fread(e, 4, 4, f) == 4 && e[2] < 1 << 28) { s.at = e[1]; s.size = e[2]; } }
    if (s.size && !fseek(f, long(s.at), SEEK_SET)) { d.resize(s.size); if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); }
    fclose(f);
    return d;
}
