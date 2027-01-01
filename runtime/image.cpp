// Loads the converted program and carries calls and exceptions between it and the runtime.
#include "curtain.hpp"
#include "guest.hpp"
#include <SDL.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <mutex>
#include <regex>
#include <set>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <sys/mman.h>
#include <unistd.h>
#include <ucontext.h>
#endif

extern "C" void guest_enter(Guest *);
extern "C" void guest_leave();
extern "C" void guest_out();
extern "C" void guest_dispatch(Guest *, u32);

static_assert(offsetof(Guest, eax) == 4 && offsetof(Guest, esp) == 32 && offsetof(Guest, eip) == 36 &&
              offsetof(Guest, frame_esp) == 40 && offsetof(Guest, new_frame) == 44 && offsetof(Guest, host_sp) == 48);

thread_local Guest *guest;
bool logging;

namespace {
constexpr u32 STUBS = 0x20000000, COMMON = 0x2000f000, BACK = 0x2000f100, FS_READ = 0x2000f200, FS_WRITE = 0x2000f300, POINTERS = 0x2000ff00;
constexpr u32 MAX_IMPORTS = (COMMON - STUBS) / 16;
struct Entry { std::string name; Handler handler; bool trace; };
bool traced(const std::string &name) {  // KOTOR_TRACE is a pattern for the names to show
    static const char *pattern = getenv("KOTOR_TRACE");
    return pattern && std::regex_search(name, std::regex(pattern));
}
std::vector<Entry> imports;             // index is the place of the stub
std::vector<std::pair<u32, u32>> labels;
u32 text_start, text_size;
std::mutex lock, log_lock;

std::unordered_map<std::string, Handler> &known() { static std::unordered_map<std::string, Handler> k; return k; }

void reserve(u32 address, u32 size) {
#ifdef _WIN32
    u32 base = address & ~0xffffu;
    if (!VirtualAlloc(at(base), size + address - base, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
#else
    if (mmap(at(address), size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != at(address))
#endif
        stop("the memory at %x is in use", address);
}
void executable(u32 address, u32 size) {
#ifdef _WIN32
    DWORD old;
    if (!VirtualProtect(at(address), size, PAGE_EXECUTE_READ, &old))
#else
    if (mprotect(at(address), size, PROT_READ | PROT_EXEC))
#endif
        stop("cannot make the program executable");
}

// Where the thread keeps its Guest *, as the operand of an instruction with the FS or GS prefix
#ifdef _WIN32
DWORD tls_slot = TlsAlloc();
u8 tls_prefix() { return 0x65; }
u32 tls_offset() { return 0x1480 + 8 * tls_slot; }
void tls_set(Guest *g) { TlsSetValue(tls_slot, g); }
#else
u8 tls_prefix() { return 0x64; }
u32 tls_offset() { return u32(uintptr_t(&guest) - uintptr_t(__builtin_thread_pointer())); }
void tls_set(Guest *) {}
#endif

struct Code {
    u8 *p;
    Code &bytes(std::initializer_list<int> list) { for (int b : list) *p++ = u8(b); return *this; }
    Code &word(u32 v) { std::memcpy(p, &v, 4); p += 4; return *this; }
};
void write_stub(u32 index) {            // mov r10d, index; jmp [common]
    Code{at<u8>(STUBS + 16 * index)}.bytes({0x41, 0xba}).word(index).bytes({0xff, 0x24, 0x25}).word(POINTERS);
}
void write_fixed() {
    *at<u64>(POINTERS) = COMMON;
    *at<u64>(POINTERS + 8) = u64(&guest_out);
    *at<u64>(POINTERS + 16) = u64(&guest_leave);
    // mov r8, [thread slot]; jmp [target]
    for (auto [where, pointer] : {std::pair<u32, u32>{COMMON, POINTERS + 8}, {BACK, POINTERS + 16}})
        Code{at<u8>(where)}.bytes({tls_prefix(), 0x4c, 0x8b, 0x04, 0x25}).word(tls_offset()).bytes({0xff, 0x24, 0x25}).word(pointer);
    // mov r10, [thread slot]; load or store r9d at the first field; then return
    for (auto [where, op] : {std::pair<u32, int>{FS_READ, 0x8b}, {FS_WRITE, 0x89}})
        Code{at<u8>(where)}.bytes({tls_prefix(), 0x4c, 0x8b, 0x14, 0x25}).word(tls_offset()).bytes({0x45, op, 0x0a})
            .bytes({0x67, 0x45, 0x8b, 0x03, 0x67, 0x45, 0x8d, 0x5b, 0x04, 0x41, 0xff, 0xe0});
}
}

static std::vector<Replacement> &replacements() { static std::vector<Replacement> all; return all; }
Replacements::Replacements(const Replacement *list, size_t count) { replacements().insert(replacements().end(), list, list + count); }
Table::Table(const Import *list, size_t count) { for (size_t i = 0; i < count; i++) known()[list[i].name] = list[i].handler; }

void note(const char *format, ...) {
    if (!logging) return;
    std::lock_guard<std::mutex> l(log_lock);
    va_list a; va_start(a, format); vfprintf(stderr, format, a); va_end(a); fputc('\n', stderr);
}

std::string where(u32 address) {
    char text[64];
    auto it = std::upper_bound(labels.begin(), labels.end(), std::make_pair(address, 0xffffffffu));
    if (address < text_start || address >= text_start + text_size || it == labels.begin()) snprintf(text, sizeof text, "%x", address);
    else { --it; snprintf(text, sizeof text, "%x+%x", it->second, address - it->first); }
    return text;
}

u32 guest_function(u32 original) {
    for (auto &l : labels) if (l.second == original) return l.first;
    stop("no function %x", original);
}

static bool returns_here(u32 v) {       // a return address follows the jump of a call
    if (v <= text_start + 7 || v >= text_start + text_size) return false;
    const u8 *c = at<u8>(v);
    return c[-5] == 0xe9 || c[-2] == 0xeb || c[-2] == 0xff || c[-3] == 0xff || c[-4] == 0xff || c[-6] == 0xff || c[-7] == 0xff;
}
static void backtrace(u32 esp) {
    if (!guest) return;
    esp = std::max(esp, guest->stack_low);      // below it, when the stack is full, there is no memory
    auto show = [](u32 a) { fprintf(stderr, "  %08x: %s\n", a, where(*at<u32>(a)).c_str()); };
    int shown = 0;
    u32 a = esp;
    for (; a < guest->stack_high && a < esp + 0x4000 && shown < 48; a += 4) if (returns_here(*at<u32>(a))) { show(a); shown++; }
    // Of a long stack also where it began
    std::vector<u32> first;
    for (u32 b = guest->stack_high - 4; b > a && first.size() < 24; b -= 4) if (returns_here(*at<u32>(b))) first.push_back(b);
    if (first.size() == 24) fprintf(stderr, "  ...\n");
    for (size_t i = first.size(); i--;) show(first[i]);
}

void stop(const char *format, ...) {
    va_list a; va_start(a, format); fprintf(stderr, "kotor: "); vfprintf(stderr, format, a); va_end(a); fputc('\n', stderr);
    if (guest) backtrace(guest->esp);
    fflush(stderr);
#ifdef _WIN32
    if (!getenv("KOTOR_QUIET")) {
        char text[1024];
        va_start(a, format); vsnprintf(text, sizeof text, format, a); va_end(a);
        MessageBoxA(nullptr, text, "KOTOR Reforged", MB_ICONERROR | MB_SETFOREGROUND);
    }
#else
    if (!getenv("KOTOR_QUIET") && !isatty(2)) {
        char text[1024];
        va_start(a, format); vsnprintf(text, sizeof text, format, a); va_end(a);
        curtain_drop();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "KOTOR Reforged", text, nullptr);
    }
#endif
    _Exit(3);
}

u32 import_dynamic(const char *name, Handler handler) {
    std::lock_guard<std::mutex> l(lock);
    for (size_t i = 0; i < imports.size(); i++) if (imports[i].name == name) return STUBS + 16 * u32(i);
    if (imports.size() >= MAX_IMPORTS) stop("too many imports");
    imports.push_back({name, handler, traced(name)});
    return STUBS + 16 * u32(imports.size() - 1);
}
u32 import_address(const char *name) {
    auto it = known().find(name);
    return it == known().end() ? 0 : import_dynamic(name, it->second);
}

extern "C" void guest_dispatch(Guest *g, u32 index) {
    Entry &e = imports[index];
    static std::set<u32> seen;
    if (e.handler) {
        const bool show = e.trace;
        static const bool stack = getenv("KOTOR_STACK");
        if (show && stack) backtrace(g->esp);
        if (show) note("%s (%x %x %x %x) from %s", e.name.c_str(), at<u32>(g->esp)[1], at<u32>(g->esp)[2], at<u32>(g->esp)[3], at<u32>(g->esp)[4], where(*at<u32>(g->esp)).c_str());
        e.handler(*g);
        if (show) note("   = %x", g->eax);
        return;
    }
    size_t sign = e.name.rfind('@');
    if (sign == std::string::npos) stop("%s is not implemented", e.name.c_str());
    { std::lock_guard<std::mutex> l(lock);
      if (seen.insert(index).second) note("%s is not implemented and answers 0", e.name.c_str()); }
    g->eip = *at<u32>(g->esp);
    g->esp += 4 + atoi(e.name.c_str() + sign + 1);
    g->eax = 0;
}

void image_load(const char *path, u32 &entry) {
    imports.reserve(MAX_IMPORTS);
    FILE *f = fopen(path, "rb");
    char magic[8]; u32 h[9];
    if (!f || fread(magic, 1, 8, f) != 8 || std::memcmp(magic, "KOTORIMG", 8) || fread(h, 4, 9, f) != 9) stop("cannot read %s", path);
    auto read = [&](void *p, size_t n) { if (fread(p, 1, n, f) != n) stop("%s is damaged", path); };
    text_start = h[0]; text_size = h[1]; entry = h[6];
#ifdef _WIN32
    // This program was loaded there and has an empty section for it: tools/fixed_place.py
    if (u64(GetModuleHandleA(nullptr)) != 0x400000) stop("this program was not loaded at 400000");
#else
    reserve(0x400000, 0x1000);          // where the program expects its own header
    reserve(0x730000, 0x836000 - 0x730000);
#endif
    reserve(h[0], (h[1] + 0xfff) & ~0xfffu);
    reserve(STUBS, 0x10000);
    read(at(h[0]), h[1]); read(at(h[2]), h[3]); read(at(h[4]), h[5]);
    for (u32 i = 0; i < h[7]; i++) {
        std::string name; int c;
        while ((c = fgetc(f)) > 0) name += char(c);
        auto it = known().find(name);
        imports.push_back({name, it == known().end() ? nullptr : it->second, traced(name)});
    }
    labels.resize(h[8]);
    read(labels.data(), 8 * size_t(h[8]));
    fclose(f);
    for (const Replacement &r : replacements()) {
        u32 from = guest_function(r.function), to = import_dynamic(r.name, r.handler);
        Code{at<u8>(from)}.bytes({0xe9}).word(to - from - 5);
    }
    executable(h[0], h[1]);
    for (u32 i = 0; i < MAX_IMPORTS; i++) write_stub(i);
    for (u32 i = 0; i < imports.size(); i++)
        if (imports[i].name == "x86_read_fs_dword" || imports[i].name == "x86_write_fs_dword")
            Code{at<u8>(STUBS + 16 * i)}.bytes({0xe9}).word((imports[i].name[4] == 'r' ? FS_READ : FS_WRITE) - (STUBS + 16 * i + 5));
}

void thread_start(u32 stack_size) {
    static u32 next = 0x100;
    Guest *g = new Guest{};
    g->stack_low = pages_alloc(stack_size);
    if (!g->stack_low) stop("no memory for a stack");
    g->stack_high = g->stack_low + stack_size;
    g->esp = g->frame_esp = g->stack_high - 64;
    g->seh = 0xffffffff;
    { std::lock_guard<std::mutex> l(lock); g->id = next += 4;
      guest = g; tls_set(g);
      static bool done = false;
      if (!done) { write_fixed(); executable(STUBS, 0x10000); done = true; } }
    u16 control = 0x27f;                // the program computes with 53-bit x87 numbers
    __asm__ volatile("fninit; fldcw %0" : : "m"(control));
}
void thread_end() { pages_free(guest->stack_low); delete guest; guest = nullptr; tls_set(nullptr); }

u64 call_words(u32 function, const u32 *words, int count) { return call_words(function, words, count, count ? words[0] : 0); }
u64 call_words(u32 function, const u32 *words, int count, u32 self) {
    Guest *g = guest;
    Guest saved = *g;
    u32 sp = (g->esp - 64) & ~15u;
    g->new_frame = sp;
    for (int i = count; i-- > 0;) *at<u32>(sp -= 4) = words[i];
    *at<u32>(sp -= 4) = BACK;
    g->esp = sp; g->eip = function; g->ecx = self;
    guest_enter(g);
    u64 result = u64(g->edx) << 32 | g->eax;
    u64 host = g->host_sp; u32 frame = g->frame_esp, seh = saved.seh, error = g->error;
    *g = saved;
    g->host_sp = host; g->frame_esp = frame; g->seh = seh; g->error = error;
    return result;
}

// ---- Exceptions, as Windows does them for 32-bit programs: a chain of handlers on the stack

namespace {
struct Record { u32 code, flags, next, address, count, info[15]; };
struct Context { u32 flags, dr[6]; u8 fpu[112]; u32 gs, fs, es, ds, edi, esi, ebx, edx, ecx, eax, ebp, eip, cs, eflags, esp, ss; u8 more[512]; };
static_assert(offsetof(Context, edi) == 0x9c && offsetof(Context, eip) == 0xb8 && offsetof(Context, esp) == 0xc4);
constexpr u32 UNWINDING = 2, TARGET = 0x20;

u32 room(Guest &g, u32 size) { g.esp = (g.esp - size) & ~15u; std::memset(at(g.esp), 0, size); return g.esp; }
void fill(Context &c, const Guest &g) {
    c.flags = 0x10007; c.edi = g.edi; c.esi = g.esi; c.ebx = g.ebx; c.edx = g.edx; c.ecx = g.ecx; c.eax = g.eax;
    c.ebp = g.ebp; c.eip = g.eip; c.esp = g.esp; c.cs = 0x1b; c.ss = c.ds = c.es = 0x23; c.fs = 0x3b; c.eflags = 0x202;
}
}
// Windows links a frame of its own while a handler runs. The C++ library relies on it: before it
// runs a catch block it unwinds, then puts back the frame that was innermost when it was called.
static void do_nested(Guest &g) { g.eip = *at<u32>(g.esp); g.esp += 4; g.eax = 1; }
static u32 call_handler(u32 record, u32 frame, u32 context, u32 pair) {
    static const u32 nested = import_dynamic("nested exception", do_nested);
    Guest &g = *guest;
    u32 seh = g.seh, node = room(g, 16);
    at<u32>(node)[0] = seh; at<u32>(node)[1] = nested;
    g.seh = node;
    u32 answer = u32(call(at<u32>(frame)[1], record, frame, context, pair));
    g.seh = seh;
    return answer;
}
u32 exception_filter;   // from SetUnhandledExceptionFilter

void raise(u32 code, u32 flags, u32 count, const u32 *info) {
    Guest &g = *guest;
    Guest state = g;                    // where the program goes on if a handler says so
    note("exception %x at %s", code, where(g.eip).c_str());
    u32 context = room(g, sizeof(Context)), record = room(g, sizeof(Record)), pair = room(g, 16);
    fill(*at<Context>(context), state);
    Record &r = *at<Record>(record);
    r.code = code; r.flags = flags; r.address = state.eip; r.count = std::min(count, 15u);
    for (u32 i = 0; i < r.count; i++) r.info[i] = info[i];
    auto resume = [&] {
        Context &c = *at<Context>(context);
        u64 host = g.host_sp; u32 frame = g.frame_esp;
        g = state;
        g.host_sp = host; g.frame_esp = frame;
        g.edi = c.edi; g.esi = c.esi; g.ebx = c.ebx; g.edx = c.edx; g.ecx = c.ecx; g.eax = c.eax; g.ebp = c.ebp; g.eip = c.eip; g.esp = c.esp;
    };
    for (u32 frame = g.seh; frame != 0xffffffff; frame = *at<u32>(frame)) {
        if (frame < g.stack_low || frame >= g.stack_high) stop("damaged chain of exception handlers");
        if (call_handler(record, frame, context, pair) == 0) return resume();
    }
    if (exception_filter) {
        at<u32>(pair)[0] = record; at<u32>(pair)[1] = context;
        if (call(exception_filter, pair) == 0xffffffff) return resume();
    }
    g = state;
    stop("unhandled exception %x at %s (%x %x)", code, where(state.eip).c_str(), count > 0 ? info[0] : 0, count > 1 ? info[1] : 0);
}

void unwind(u32 target, u32 record, u32 value) {
    Guest &g = *guest;
    Guest state = g;
    u32 context = room(g, sizeof(Context)), pair = room(g, 16);
    fill(*at<Context>(context), state);
    if (!record) {
        record = room(g, sizeof(Record));
        at<Record>(record)->code = 0xc0000027;
    }
    Record &r = *at<Record>(record);
    r.flags |= UNWINDING | (target ? 0 : 4);
    while (g.seh != 0xffffffff && g.seh != target) {
        u32 frame = g.seh;
        call_handler(record, frame, context, pair);
        g.seh = *at<u32>(frame);
    }
    u32 seh = g.seh; u64 host = g.host_sp; u32 frame = g.frame_esp;
    g = state;
    g.seh = seh; g.host_sp = host; g.frame_esp = frame; g.eax = value;
}

// ---- Faults of the processor inside the program become its exceptions

static thread_local struct { u32 code, count, info[2]; } fault;
extern "C" void guest_fault(Guest *g, u32) {
    if (!getenv("KOTOR_NOTRACE")) { fprintf(stderr, "kotor: fault %x at %s, address %x\n", fault.code, where(g->eip).c_str(), fault.info[1]); backtrace(g->esp); }
    // The handlers of the program need the stack too: with a full one the program would end without a word
    if (fault.code == 0xc0000005 && g->esp < g->stack_low + 0x1000) stop("the stack of the game is full, at %s", where(g->eip).c_str());
    raise(fault.code, 0, fault.count, fault.info);
}
static u32 fault_stub;
static bool of_program(u64 rip) {   // also when it jumped to an address without code
    return (rip >= text_start && rip < text_start + text_size) || rip < 0x10000;
}
static void on_fault(Guest &g) { guest_fault(&g, 0); }

#ifdef _WIN32
static LONG CALLBACK handler(EXCEPTION_POINTERS *p) {
    CONTEXT &c = *p->ContextRecord; EXCEPTION_RECORD &r = *p->ExceptionRecord;
    if (!guest || !of_program(c.Rip)) return EXCEPTION_CONTINUE_SEARCH;
    fault.code = r.ExceptionCode; fault.count = r.NumberParameters < 2 ? r.NumberParameters : 2;
    for (u32 i = 0; i < fault.count; i++) fault.info[i] = u32(r.ExceptionInformation[i]);
    guest->eip = u32(c.Rip); c.R11 = u32(c.R11);
    c.R8 = u64(guest); c.R10 = (fault_stub - STUBS) / 16;
    c.Rip = u64(&guest_out);
    return EXCEPTION_CONTINUE_EXECUTION;
}
#else
static void handler(int number, siginfo_t *s, void *p) {
    auto &c = static_cast<ucontext_t *>(p)->uc_mcontext.gregs;
    u64 rip = c[REG_RIP];
    if (!guest || !of_program(rip)) {
        if (guest) {
            fprintf(stderr, "kotor: signal %d in the runtime at %llx, address %p, last import from:\n", number, (unsigned long long)rip, s->si_addr);
            backtrace(guest->esp);
        }
        signal(number, SIG_DFL);
        return;
    }
    fault.code = number == SIGFPE ? 0xc0000094 : number == SIGILL ? 0xc000001d : number == SIGTRAP ? 0x80000003 : 0xc0000005;
    fault.count = fault.code == 0xc0000005 ? 2 : 0;
    fault.info[0] = (c[REG_ERR] >> 1) & 1; fault.info[1] = u32(uintptr_t(s->si_addr));
    guest->eip = u32(rip);
    c[REG_R8] = greg_t(guest); c[REG_R10] = (fault_stub - STUBS) / 16;
    c[REG_RIP] = greg_t(&guest_out);
}
#endif

void faults_start() {
    fault_stub = import_dynamic("processor fault", on_fault);
#ifdef _WIN32
    AddVectoredExceptionHandler(1, handler);
#else
    static char alternate[65536];
    stack_t st{alternate, 0, sizeof alternate}; sigaltstack(&st, nullptr);
    struct sigaction a{};
    a.sa_sigaction = handler; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    for (int n : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGTRAP}) sigaction(n, &a, nullptr);
#endif
}
