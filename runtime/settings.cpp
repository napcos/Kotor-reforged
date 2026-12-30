#include "settings.hpp"
#include "files.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <strings.h>

static bool lines_of(const char *file, std::vector<std::string> &lines) {
    FILE *f = fopen(host_path(file).c_str(), "rb");
    if (!f) return false;
    std::string line;
    for (int c; (c = fgetc(f)) != EOF;) if (c == '\n') { lines.push_back(line); line.clear(); } else if (c != '\r') line += char(c);
    if (!line.empty()) lines.push_back(line);
    fclose(f);
    return true;
}
static bool is_section(const std::string &line, const char *section) {
    const size_t n = std::strlen(section);
    return line.size() >= n + 2 && line[0] == '[' && !strncasecmp(line.c_str() + 1, section, n) && line[n + 1] == ']';
}
static bool is_name(const std::string &line, const std::string &name) { return line.size() > name.size() && line[name.size()] == '=' && !strncasecmp(line.c_str(), name.c_str(), name.size()); }

std::string setting(const char *file, const char *section, const char *name) {
    std::vector<std::string> lines;
    lines_of(file, lines);
    bool here = false;
    for (const std::string &l : lines) {
        if (!l.empty() && l[0] == '[') here = is_section(l, section);
        else if (here && is_name(l, name)) return l.substr(std::strlen(name) + 1);
    }
    return "";
}
int setting(const char *file, const char *section, const char *name, int otherwise) { const std::string v = setting(file, section, name); return v.empty() ? otherwise : std::atoi(v.c_str()); }

bool settings_change(const char *file, const char *section, const std::vector<std::pair<std::string, std::string>> &values) {
    std::vector<std::string> lines;
    lines_of(file, lines);
    size_t begin = 0;
    while (begin < lines.size() && !is_section(lines[begin], section)) begin++;
    if (begin == lines.size()) { if (begin && !lines.back().empty()) { lines.push_back(""); begin++; } lines.push_back("[" + std::string(section) + "]"); }
    size_t end = ++begin;
    while (end < lines.size() && (lines[end].empty() || lines[end][0] != '[')) end++;
    while (end > begin && lines[end - 1].empty()) end--;        // new lines come before the empty ones
    bool changed = false;
    for (const auto &[name, value] : values) {
        const std::string line = name + "=" + value;
        size_t i = begin;
        while (i < end && !is_name(lines[i], name)) i++;
        if (i < end && lines[i] == line) continue;
        if (i < end) lines[i] = line; else lines.insert(lines.begin() + std::ptrdiff_t(end++), line);
        changed = true;
    }
    if (!changed) return true;
    // First a new file, then its name: the old one is not lost if something goes wrong
    const std::string path = host_path(file), fresh = path + ".new";
    FILE *f = fopen(fresh.c_str(), "wb");
    if (!f) { note("cannot write %s", fresh.c_str()); return false; }
    for (const std::string &l : lines) fprintf(f, "%s\r\n", l.c_str());
    bool good = !ferror(f);
    good = !fclose(f) && good;
#ifdef _WIN32
    if (good) remove(path.c_str());
#endif
    if (!good || rename(fresh.c_str(), path.c_str())) { remove(fresh.c_str()); note("cannot write %s", path.c_str()); return false; }
    return true;
}
