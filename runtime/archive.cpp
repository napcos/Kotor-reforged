#include "archive.hpp"
#include "launcher.hpp"
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <memory>
#ifndef KOTOR_NO_ARCHIVES
#define LIBARCHIVE_STATIC
#include <archive.h>
#include <archive_entry.h>
#endif

bool is_archive(const std::string &file) {
    const size_t dot = file.rfind('.');
    if (dot == std::string::npos) return false;
    for (const char *e : {".zip", ".7z", ".rar"}) if (!SDL_strcasecmp(file.c_str() + dot, e)) return true;
    return false;
}
#ifdef KOTOR_NO_ARCHIVES
std::string archive_list(const std::string &, std::vector<Packed> &) { return say("Questo programma è stato compilato senza libarchive.", "This program was compiled without libarchive."); }
std::string archive_extract(const std::string &, const std::function<std::string(size_t)> &, const std::function<void(u64)> &, const std::atomic<bool> &) { return "libarchive"; }
#else
namespace {
using Reader = std::unique_ptr<archive, int (*)(archive *)>;
std::string damaged(archive *a) {
    const char *why = archive_error_string(a);
    return std::string(say("Il file non è completo o non si può leggere", "The file is incomplete or cannot be read")) + (why ? std::string(": ") + why : ".");
}
// Gives each file to `f`, which returns what went wrong
std::string each(const std::string &file, const std::function<std::string(archive *, archive_entry *)> &f) {
    const Reader a(archive_read_new(), archive_read_free);
    archive_read_support_format_zip_seekable(a.get()); archive_read_support_format_7zip(a.get());
    archive_read_support_format_rar(a.get()); archive_read_support_format_rar5(a.get());
    if (archive_read_open_filename(a.get(), file.c_str(), 1 << 18) != ARCHIVE_OK) return damaged(a.get());
    archive_entry *e;
    int r;
    while ((r = archive_read_next_header(a.get(), &e)) == ARCHIVE_OK || r == ARCHIVE_WARN)
        if (archive_entry_filetype(e) == AE_IFREG) if (const std::string wrong = f(a.get(), e); !wrong.empty()) return wrong;
    return r == ARCHIVE_EOF ? "" : damaged(a.get());
}
}
std::string archive_list(const std::string &file, std::vector<Packed> &files) {
    return each(file, [&](archive *, archive_entry *e) {
        const char *n = archive_entry_pathname_utf8(e);
        if (!n) n = archive_entry_pathname(e);
        std::string name = n ? n : "";
        std::replace(name.begin(), name.end(), '\\', '/');
        files.push_back({name, u64(std::max<la_int64_t>(archive_entry_size(e), 0))});
        return std::string();
    });
}
std::string archive_extract(const std::string &file, const std::function<std::string(size_t)> &place, const std::function<void(u64)> &done, const std::atomic<bool> &cancel) {
    size_t number = 0; u64 written = 0;
    return each(file, [&](archive *a, archive_entry *) -> std::string {
        const std::string to = place(number++);
        if (to.empty()) return "";
        const std::string cannot = say("Non riesco a scrivere il file ", "Cannot write the file ") + to;
        const std::unique_ptr<FILE, int (*)(FILE *)> f(fopen(to.c_str(), "wb"), fclose);
        if (!f) return cannot;
        std::vector<char> part(1 << 18);
        la_ssize_t n;
        while ((n = archive_read_data(a, part.data(), part.size())) > 0) {
            if (cancel) return say("Annullato.", "Cancelled.");
            if (fwrite(part.data(), 1, size_t(n), f.get()) != size_t(n)) return cannot;
            done(written += u64(n));
        }
        if (n < 0) return damaged(a);
        return fflush(f.get()) ? cannot : "";
    });
}
#endif
