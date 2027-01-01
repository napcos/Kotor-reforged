// The part of kernel32 that is not about files: memory, threads, text, and small answers.
#include "files.hpp"
#include <SDL.h>
#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

static u32 fail(u32 error, u32 result = 0) { guest->error = error; return result; }

// ---- Memory
static std::mutex region_lock;
static std::map<u32, u32> regions;      // from VirtualAlloc
static u32 win_VirtualAlloc(u32 address, u32 size, u32 type, u32) {
    if (address && !(type & 0x2000)) return address & ~0xfffu;      // everything reserved is already usable
    if (address) return fail(487);
    u32 p = pages_alloc(size);
    if (!p) return fail(8);
    std::lock_guard<std::mutex> l(region_lock); regions[p] = size;
    return p;
}
static u32 win_VirtualFree(u32 address, u32 size, u32 type) {
    if (type & 0x4000) { std::memset(at(address), 0, size); return 1; }
    { std::lock_guard<std::mutex> l(region_lock); if (!regions.erase(address)) return fail(487); }
    pages_free(address);
    return 1;
}
static u32 win_VirtualProtect(u32, u32, u32 protection, u32 *old) { if (old) *old = protection; return 1; }
static u32 win_VirtualQuery(u32 address, u32 *out, u32) {
    std::memset(out, 0, 28);
    u32 page = address & ~0xfffu;
    out[0] = page;
    if ((address >= 0x73d000 && address < 0x836000) || (address >= 0x10000000 && address < 0x20000000)) {
        bool data = address >= 0x78d000 && address < 0x836000;
        out[1] = 0x400000; out[2] = 0x80; out[3] = data ? 0x836000 - page : 0x78d000 - page;
        if (address >= 0x10000000) out[3] = 0x1000;
        out[4] = 0x1000; out[5] = data ? 4 : address >= 0x10000000 ? 0x20 : 2; out[6] = 0x1000000;
    } else if (address >= guest->stack_low && address < guest->stack_high) {
        out[1] = guest->stack_low; out[2] = 4; out[3] = guest->stack_high - page; out[4] = 0x1000; out[5] = 4; out[6] = 0x20000;
    } else if (u32 size = pages_size(address)) {
        out[1] = page; out[2] = 4; out[3] = size; out[4] = 0x1000; out[5] = 4; out[6] = 0x20000;
    } else { out[3] = 0x1000; out[4] = 0x10000; out[5] = 1; }
    return 28;
}
static u32 win_IsBadReadPtr(u32 p, u32 n) { return n && !guest_readable(p, n); }
static u32 win_IsBadWritePtr(u32 p, u32 n) { return n && !guest_writable(p, n); }
static u32 win_IsBadCodePtr(u32 p) { return !(p >= 0x10000000 && p < 0x20010000); }
static u32 win_HeapCreate(u32, u32, u32) { return 0x20; }
static u32 win_HeapDestroy(u32) { return 1; }
static u32 win_HeapAlloc(u32, u32, u32 size) { u32 p = guest_alloc(size); return p ? p : fail(8); }
static u32 win_HeapFree(u32, u32, u32 p) { guest_free(p); return 1; }
static u32 win_HeapSize(u32, u32, u32 p) { return guest_size(p); }
static u32 win_HeapReAlloc(u32, u32 flags, u32 p, u32 size) {
    u32 old = guest_size(p);
    if (old == 0xffffffff) return 0;
    if (flags & 0x10) return size <= old ? p : 0;
    u32 q = guest_alloc(size);
    if (!q) return fail(8);
    std::memcpy(at(q), at(p), std::min(old, size));
    guest_free(p);
    return q;
}
static u32 win_LocalFree(u32 p) { guest_free(p); return 0; }
static void win_GlobalMemoryStatus(u32 *s) {
    s[0] = 32; s[1] = 25; s[2] = 0x7fffffff; s[3] = 0x60000000; s[4] = 0x7fffffff; s[5] = 0x7fffffff; s[6] = 0x7ffe0000; s[7] = 0x60000000;
}

// ---- Threads. A handle can be waited for until it is signalled.
struct Waitable : Object { bool set = false, manual = true; };
struct Event : Waitable {};
struct Mutex : Waitable { u32 owner = 0, count = 0; };
struct Thread : Waitable { u32 code = 259; bool go = false; u32 id = 0; };  // go: resumed and not yet suspended again
static std::mutex wait_lock;
static std::condition_variable wait_change;
static std::map<std::string, u32> names;
static thread_local std::shared_ptr<Thread> self;
struct ThreadExit { u32 code; };

static u32 win_WaitForSingleObject(u32 h, u32 ms) {
    if (h == 0xfffffffe || h == 0xffffffff) return 258;
    auto w = std::dynamic_pointer_cast<Waitable>(handle_get(h));
    if (!w) return fail(6, 0xffffffff);
    u32 id = guest->id;
    std::unique_lock<std::mutex> l(wait_lock);
    auto m = std::dynamic_pointer_cast<Mutex>(w);
    auto ready = [&] { return m ? !m->count || m->owner == id : w->set; };
    if (ms == 0xffffffff) wait_change.wait(l, ready);
    else if (!wait_change.wait_for(l, std::chrono::milliseconds(ms), ready)) return 258;
    if (m) { m->owner = id; m->count++; }
    else if (!w->manual) w->set = false;
    return 0;
}
static u32 win_CreateEventA(u32, u32 manual, u32 set, const char *) {
    auto e = std::make_shared<Event>(); e->manual = manual; e->set = set;
    return handle_new(e);
}
static u32 win_SetEvent(u32 h) {
    auto e = std::dynamic_pointer_cast<Event>(handle_get(h));
    if (!e) return fail(6);
    { std::lock_guard<std::mutex> l(wait_lock); e->set = true; }
    wait_change.notify_all();
    return 1;
}
static u32 win_CreateMutexA(u32, u32 own, const char *name) {
    guest->error = 0;
    if (name && names.count(name)) { guest->error = 183; return names[name]; }
    auto m = std::make_shared<Mutex>();
    if (own) { m->owner = guest->id; m->count = 1; }
    u32 h = handle_new(m);
    if (name) names[name] = h;
    return h;
}
// The loading threads suspend themselves when they have no work. A resume that comes just before
// that is kept, so the work it announces is not lost, as can happen on Windows.
static void park() {
    std::unique_lock<std::mutex> l(wait_lock);
    wait_change.wait(l, [] { return self->go; });
    self->go = false;
}
static u32 win_SuspendThread(u32 h) {
    if (!self || handle_get(h) != self) { note("SuspendThread for another thread is not supported"); return fail(5, 0xffffffff); }
    park();
    return 0;
}
static u32 win_CreateThread(u32, u32 stack, u32 function, u32 parameter, u32 flags, u32 *id) {
    auto t = std::make_shared<Thread>();
    u32 h = handle_new(t);
    std::atomic<u32> started{0};
    std::thread([=, &started] {
        self = t;
        thread_start(std::max(stack, 0x100000u));
        t->id = guest->id;
        started = guest->id;
        if (flags & 4) park();
        u32 code = u32(call(function, parameter));
        { std::lock_guard<std::mutex> l(wait_lock); t->code = code; t->set = true; }
        wait_change.notify_all();
        thread_end();
    }).detach();
    while (!started) std::this_thread::yield();
    if (id) *id = started;
    note("thread %x at %s", u32(started), where(function).c_str());
    return h;
}
static void win_ExitThread(u32 code) {
    if (!self) exit(int(code));
    { std::lock_guard<std::mutex> l(wait_lock); self->code = code; self->set = true; }
    wait_change.notify_all();
    for (;;) std::this_thread::sleep_for(std::chrono::hours(24));   // its host stack has nothing to clean
}
static u32 win_ResumeThread(u32 h) {
    auto t = std::dynamic_pointer_cast<Thread>(handle_get(h));
    if (!t) return fail(6, 0xffffffff);
    { std::lock_guard<std::mutex> l(wait_lock); t->go = true; }
    wait_change.notify_all();
    return 1;
}
static u32 win_GetExitCodeThread(u32 h, u32 *code) { auto t = std::dynamic_pointer_cast<Thread>(handle_get(h)); if (!t) return fail(6); *code = t->code; return 1; }
static u32 win_SetThreadPriority(u32, i32) { return 1; }
static u32 win_GetCurrentThread() { return 0xfffffffe; }
static u32 win_GetCurrentThreadId() { return guest->id; }
static u32 win_GetCurrentProcess() { return 0xffffffff; }
static u32 win_GetCurrentProcessId() { return 0x40; }
static u32 win_SetPriorityClass(u32, u32) { return 1; }
static void win_Sleep(u32 ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
[[noreturn]] static void leave(u32 code) { note("the program ended with %u", code); fflush(nullptr); _Exit(int(code)); }
// At its normal end the original answers with the last message of its window, such as 13 when the last key was Enter: other programs take it for an
// error. Only then it calls CoUninitialize.
static bool good_end;
static void win_ExitProcess(u32 code) { leave(good_end ? 0 : code); }
static u32 win_TerminateProcess(u32, u32 code) { leave(code); }

static thread_local u32 tls[1088];
static bool tls_used[1088];
static std::mutex tls_lock;
static u32 win_TlsAlloc() { std::lock_guard<std::mutex> l(tls_lock); for (u32 i = 0; i < 1088; i++) if (!tls_used[i]) { tls_used[i] = true; return i; } return 0xffffffff; }
static u32 win_TlsFree(u32 i) { tls_used[i % 1088] = false; return 1; }
static u32 win_TlsGetValue(u32 i) { guest->error = 0; return i < 1088 ? tls[i] : 0; }
static u32 win_TlsSetValue(u32 i, u32 v) { if (i >= 1088) return fail(87); tls[i] = v; return 1; }

// A critical section is 24 bytes in the program, which keeps the number of a real lock in the first four.
static std::vector<std::recursive_mutex *> sections{nullptr};
static std::mutex section_lock;
static std::recursive_mutex &section(u32 *s) {
    std::lock_guard<std::mutex> l(section_lock);
    if (!s[0] || s[0] >= sections.size() || s[5] != 0x4b4f544f) { sections.push_back(new std::recursive_mutex); s[0] = u32(sections.size() - 1); s[5] = 0x4b4f544f; }
    return *sections[s[0]];
}
static void win_InitializeCriticalSection(u32 *s) { std::memset(s, 0, 24); section(s); }
static u32 win_InitializeCriticalSectionAndSpinCount(u32 *s, u32) { win_InitializeCriticalSection(s); return 1; }
static void win_DeleteCriticalSection(u32 *s) { std::memset(s, 0, 24); }
static void win_EnterCriticalSection(u32 *s) { section(s).lock(); }
static void win_LeaveCriticalSection(u32 *s) { section(s).unlock(); }

// ---- Exceptions
static void set_result(Guest &g, u32 args, u32 value) { g.eip = *at<u32>(g.esp); g.esp += 4 + args * 4; g.eax = value; }
static void do_RaiseException(Guest &g) {
    u32 *a = at<u32>(g.esp) + 1, code = a[0], flags = a[1], count = a[2], info[15] = {};
    if (a[3]) for (u32 i = 0; i < count && i < 15; i++) info[i] = at<u32>(a[3])[i]; else count = 0;
    set_result(g, 4, 0);
    raise(code, flags & 1, count, info);
}
static void do_RtlUnwind(Guest &g) {
    u32 *a = at<u32>(g.esp) + 1, frame = a[0], record = a[2], value = a[3];
    set_result(g, 4, value);
    unwind(frame, record, value);
}
static void do_int(Guest &g) { set_result(g, 0, g.eax); raise(0x80000003, 0, 0, nullptr); }
static u32 win_SetUnhandledExceptionFilter(u32 f) { std::swap(exception_filter, f); return f; }
static u32 win_UnhandledExceptionFilter(u32 *p) {
    u32 *r = at<u32>(p[0]);
    stop("unhandled exception %x at %s (%x %x)", r[0], where(r[3]).c_str(), r[5], r[6]);
}
static u32 win_GetLastError() { return guest->error; }
static void win_SetLastError(u32 e) { guest->error = e; }

// ---- Answers about the system
static u32 win_GetVersionExA(u32 *v) { v[1] = 5; v[2] = 1; v[3] = 2600; v[4] = 2; std::strcpy(reinterpret_cast<char *>(v + 5), "Service Pack 3"); return 1; }
static u32 win_GetTickCount() { return SDL_GetTicks(); }
static u32 win_QueryPerformanceCounter(u64 *t) { u64 v = u64(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); std::memcpy(t, &v, 8); return 1; }
static u32 win_QueryPerformanceFrequency(u64 *t) { u64 v = 1000000; std::memcpy(t, &v, 8); return 1; }
static void win_GetSystemInfo(u32 *s) { std::memset(s, 0, 36); s[1] = 0x1000; s[2] = 0x10000; s[3] = 0x7ffeffff; s[4] = 1; s[5] = 1; s[6] = 586; s[7] = 0x10000; s[8] = 6; }
static void win_GetStartupInfoA(u32 *s) { std::memset(s, 0, 68); s[0] = 68; }
static u32 text(const char *s) { u32 p = guest_alloc(u32(std::strlen(s) + 2)); std::strcpy(at<char>(p), s); return p; }
static u32 win_GetCommandLineA() { static u32 p = text("\"C:\\KOTOR\\swkotor.exe\""); return p; }
static u32 win_GetEnvironmentStrings() { static u32 p = text("PATH=C:\\KOTOR"); return p; }
static u32 win_GetEnvironmentStringsW() { return 0; }      // the C library then asks for the other form
static u32 win_FreeEnvironmentStringsA(u32) { return 1; }
static u32 win_FreeEnvironmentStringsW(u32) { return 1; }
static u32 win_SetEnvironmentVariableA(const char *, const char *) { return 1; }
static u32 win_SetHandleCount(u32 n) { return n; }
static u32 win_FormatMessageA(u32 flags, u32, u32 code, u32, u32 to, u32 size, u32) {
    char s[64]; snprintf(s, sizeof s, "Error %u.\r\n", code);
    if (flags & 0x100) *at<u32>(to) = text(s);
    else if (size > std::strlen(s)) std::strcpy(at<char>(to), s); else return 0;
    return u32(std::strlen(s));
}

static void do_GetProcAddress(Guest &g) {
    u32 name = at<u32>(g.esp)[2];
    u32 p = name < 0x10000 ? 0 : import_address(at<char>(name));
    if (!p) note("GetProcAddress: no %s", name < 0x10000 ? "number" : at<char>(name));
    set_result(g, 2, p);
}
static u32 module(const char *name) {
    if (!name) return 0x400000;
    std::string s;
    for (const char *c = name; *c && *c != '.'; c++) s += char(*c | 32);
    if (s == "kernel32") return 0x7c800000;
    if (s == "user32") return 0x7e410000;
    return fail(126);
}
static u32 win_GetModuleHandleA(const char *n) { return module(n); }
static u32 win_LoadLibraryA(const char *n) { u32 m = module(n); if (!m) note("no library %s", n); return m; }

// ---- Text, in the Windows-1252 code page
static const u16 high[32] = {0x20ac, 0x81, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f,
                             0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178};
static u16 wide(u8 c) { return c >= 0x80 && c < 0xa0 ? high[c - 0x80] : c; }
static u8 narrow(u16 c) { if (c < 0x80 || (c >= 0xa0 && c < 0x100)) return u8(c); for (int i = 0; i < 32; i++) if (high[i] == c) return u8(0x80 + i); return '?'; }
static bool is_lower(u16 c) { return (c >= 'a' && c <= 'z') || (c >= 0xdf && c <= 0xff && c != 0xf7) || c == 0x161 || c == 0x153 || c == 0x17e; }
static bool is_upper(u16 c) { return (c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7) || c == 0x160 || c == 0x152 || c == 0x17d || c == 0x178; }
static u16 to_lower(u16 c) { return !is_upper(c) ? c : c == 0x178 ? 0xff : c < 0x100 ? c + 32 : c + 1; }
static u16 to_upper(u16 c) { return !is_lower(c) || c == 0xdf ? c : c == 0xff ? 0x178 : c < 0x100 ? c - 32 : c - 1; }
static u16 kind(u16 c) {
    u16 t = 0;
    if (is_upper(c)) t |= 0x101; else if (is_lower(c) || c == 0xaa || c == 0xba || c == 0xb5 || c == 0x192) t |= 0x102;
    if (c >= '0' && c <= '9') t |= 4;
    if (c == ' ' || (c >= 9 && c <= 13) || c == 0xa0) t |= 8;
    if (c == ' ' || c == 9 || c == 0xa0) t |= 0x40;
    if (c < 32 || (c >= 0x7f && c < 0xa0)) t |= 0x20;
    if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f')) t |= 0x80;
    if (!t) t = 0x10;
    return t;
}
template <class C> static u32 length(const C *s, i32 n) { if (n >= 0) return u32(n); u32 i = 0; while (s[i]) i++; return i + 1; }
static u32 win_MultiByteToWideChar(u32, u32, const u8 *s, i32 n, u16 *to, i32 room) {
    u32 k = length(s, n);
    if (!room) return k;
    if (u32(room) < k) return fail(122);
    for (u32 i = 0; i < k; i++) to[i] = wide(s[i]);
    return k;
}
static u32 win_WideCharToMultiByte(u32, u32, const u16 *s, i32 n, u8 *to, i32 room, u32, u32 *lost) {
    u32 k = length(s, n);
    if (lost) *lost = 0;
    if (!room) return k;
    if (u32(room) < k) return fail(122);
    for (u32 i = 0; i < k; i++) to[i] = narrow(s[i]);
    return k;
}
static u32 win_GetStringTypeW(u32 type, const u16 *s, i32 n, u16 *out) { u32 k = length(s, n); for (u32 i = 0; i < k; i++) out[i] = type == 1 ? kind(s[i]) : 0; return 1; }
static u32 win_GetStringTypeA(u32, u32 type, const u8 *s, i32 n, u16 *out) { u32 k = length(s, n); for (u32 i = 0; i < k; i++) out[i] = type == 1 ? kind(wide(s[i])) : 0; return 1; }
template <class C> static u32 map(u32 flags, const C *s, i32 n, C *to, i32 room) {
    u32 k = length(s, n);
    if (flags & 0x400) return fail(120);        // sort keys
    if (!room) return k;
    if (u32(room) < k) return fail(122);
    for (u32 i = 0; i < k; i++) {
        u16 c = sizeof(C) == 1 ? wide(u8(s[i])) : u16(s[i]);
        if (flags & 0x100) c = to_lower(c);
        if (flags & 0x200) c = to_upper(c);
        to[i] = sizeof(C) == 1 ? C(narrow(c)) : C(c);
    }
    return k;
}
static u32 win_LCMapStringA(u32, u32 f, const u8 *s, i32 n, u8 *t, i32 r) { return map(f, s, n, t, r); }
static u32 win_LCMapStringW(u32, u32 f, const u16 *s, i32 n, u16 *t, i32 r) { return map(f, s, n, t, r); }
template <class C> static u32 compare(u32 flags, const C *a, i32 n, const C *b, i32 m) {
    u32 x = n < 0 ? length(a, n) - 1 : u32(n), y = m < 0 ? length(b, m) - 1 : u32(m);
    for (int pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < x || i < y; i++) {
            u16 p = i < x ? sizeof(C) == 1 ? wide(u8(a[i])) : u16(a[i]) : 0, q = i < y ? sizeof(C) == 1 ? wide(u8(b[i])) : u16(b[i]) : 0;
            if (!pass) { p = to_lower(p); q = to_lower(q); if (p != q) return p < q ? 1 : 3; }
            else if (!(flags & 1) && p != q) return is_lower(p) ? 1 : 3;
        }
    return 2;
}
static u32 win_CompareStringA(u32, u32 f, const u8 *a, i32 n, const u8 *b, i32 m) { return compare(f, a, n, b, m); }
static u32 win_CompareStringW(u32, u32 f, const u16 *a, i32 n, const u16 *b, i32 m) { return compare(f, a, n, b, m); }
static u32 win_lstrlenA(const char *s) { return s ? u32(std::strlen(s)) : 0; }
static u32 win_GetACP() { return 1252; }
static u32 win_GetOEMCP() { return 437; }
static u32 win_IsValidCodePage(u32 p) { return p == 1252 || p == 437; }
static u32 win_GetCPInfo(u32, u8 *i) { std::memset(i, 0, 20); i[0] = 1; i[4] = '?'; return 1; }
static u32 win_IsValidLocale(u32, u32) { return 1; }
static u32 win_GetUserDefaultLCID() { return 0x409; }
static const char *locale(u32 type) {
    switch (type & 0xffff) {
    case 0x1: return "0409"; case 0x2: case 0x1001: return "English"; case 0x3: return "ENU"; case 0x5: return "1"; case 0x6: case 0x1002: return "United States";
    case 0x7: return "USA"; case 0x9: return "0409"; case 0xb: return "437"; case 0xe: return "."; case 0xf: return ","; case 0x10: return "3;0";
    case 0x14: return "$"; case 0x59: return "en"; case 0x5a: return "US"; case 0x1004: return "1252"; default: return "";
    }
}
static u32 win_GetLocaleInfoA(u32, u32 type, char *to, i32 room) {
    const char *s = locale(type); u32 n = u32(std::strlen(s) + 1);
    if (!room) return n;
    if (u32(room) < n) return fail(122);
    std::memcpy(to, s, n);
    return n;
}
static u32 win_GetLocaleInfoW(u32, u32 type, u16 *to, i32 room) {
    const char *s = locale(type); u32 n = u32(std::strlen(s) + 1);
    if (!room) return n;
    if (u32(room) < n) return fail(122);
    for (u32 i = 0; i < n; i++) to[i] = u8(s[i]);
    return n;
}
static u32 win_EnumSystemLocalesA(u32 f, u32) { u32 s = text("00000409"); call(f, s); guest_free(s); return 1; }

// ---- Other small libraries
static u32 win_CoInitialize(u32) { return 0; }
static void win_CoUninitialize() { good_end = true; }
static u32 win_GetFileVersionInfoSizeA(const char *, u32 *h) { if (h) *h = 0; return fail(1812); }
static u32 win_GetFileVersionInfoA(const char *, u32, u32, u32) { return fail(1812); }
static u32 win_VerQueryValueA(u32, const char *, u32, u32) { return 0; }

static const Import list[] = {
    {"RaiseException", do_RaiseException}, {"RtlUnwind", do_RtlUnwind}, {"x86_int", do_int}, {"GetProcAddress", do_GetProcAddress},
    IMPORT(VirtualAlloc), IMPORT(VirtualFree), IMPORT(VirtualProtect), IMPORT(VirtualQuery), IMPORT(IsBadReadPtr), IMPORT(IsBadWritePtr), IMPORT(IsBadCodePtr),
    IMPORT(HeapCreate), IMPORT(HeapDestroy), IMPORT(HeapAlloc), IMPORT(HeapFree), IMPORT(HeapSize), IMPORT(HeapReAlloc), IMPORT(LocalFree), IMPORT(GlobalMemoryStatus),
    IMPORT(WaitForSingleObject), IMPORT(CreateEventA), IMPORT(SetEvent), IMPORT(CreateMutexA), IMPORT(CreateThread), IMPORT(ExitThread), IMPORT(ResumeThread),
    IMPORT(SuspendThread), IMPORT(GetExitCodeThread), IMPORT(SetThreadPriority), IMPORT(GetCurrentThread), IMPORT(GetCurrentThreadId), IMPORT(GetCurrentProcess),
    IMPORT(GetCurrentProcessId), IMPORT(SetPriorityClass), IMPORT(Sleep), IMPORT(ExitProcess), IMPORT(TerminateProcess),
    IMPORT(TlsAlloc), IMPORT(TlsFree), IMPORT(TlsGetValue), IMPORT(TlsSetValue),
    IMPORT(InitializeCriticalSection), IMPORT(InitializeCriticalSectionAndSpinCount), IMPORT(DeleteCriticalSection), IMPORT(EnterCriticalSection), IMPORT(LeaveCriticalSection),
    IMPORT(SetUnhandledExceptionFilter), IMPORT(UnhandledExceptionFilter), IMPORT(GetLastError), IMPORT(SetLastError),
    IMPORT(GetVersionExA), IMPORT(GetTickCount), IMPORT(QueryPerformanceCounter), IMPORT(QueryPerformanceFrequency), IMPORT(GetSystemInfo), IMPORT(GetStartupInfoA),
    IMPORT(GetCommandLineA), IMPORT(GetEnvironmentStrings), IMPORT(GetEnvironmentStringsW), IMPORT(FreeEnvironmentStringsA), IMPORT(FreeEnvironmentStringsW),
    IMPORT(SetEnvironmentVariableA), IMPORT(SetHandleCount), IMPORT(FormatMessageA), IMPORT(GetModuleHandleA), IMPORT(LoadLibraryA),
    IMPORT(MultiByteToWideChar), IMPORT(WideCharToMultiByte), IMPORT(GetStringTypeW), IMPORT(GetStringTypeA), IMPORT(LCMapStringA), IMPORT(LCMapStringW),
    IMPORT(CompareStringA), IMPORT(CompareStringW), IMPORT(lstrlenA), IMPORT(GetACP), IMPORT(GetOEMCP), IMPORT(IsValidCodePage), IMPORT(GetCPInfo), IMPORT(IsValidLocale),
    IMPORT(GetUserDefaultLCID), IMPORT(GetLocaleInfoA), IMPORT(GetLocaleInfoW), IMPORT(EnumSystemLocalesA),
    IMPORT(CoInitialize), IMPORT(CoUninitialize), IMPORT(GetFileVersionInfoSizeA), IMPORT(GetFileVersionInfoA), IMPORT(VerQueryValueA),
};
static Table table(list, std::size(list));
