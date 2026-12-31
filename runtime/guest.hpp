// The converted program as the runtime sees it: its registers, its memory, and how to call it.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>

using i8 = int8_t; using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using i32 = int32_t; using u64 = uint64_t;

struct Guest {              // one for each thread; entry.asm knows these offsets
    u32 seh;                // fs:[0], the innermost exception handler
    u32 eax, ecx, edx, ebx, ebp, esi, edi, esp, eip;
    u32 frame_esp;          // stack pointer of the program when the innermost callback began
    u32 new_frame;
    u64 host_sp;
    u32 error;              // GetLastError
    u32 id, stack_low, stack_high;
};
extern thread_local Guest *guest;

// Pointers of the program are 32-bit; all its memory is below 2 GB.
template <class T = void> T *at(u32 address) { return reinterpret_cast<T *>(uintptr_t(address)); }
u32 low(const void *p);     // stops the program when the address does not fit

u32 guest_alloc(u32 size);  // zeroed, 16-byte aligned
void guest_free(u32 address);
u32 guest_size(u32 address);
u32 pages_alloc(u32 size, u32 align = 0x10000);
void pages_free(u32 address);
u32 pages_size(u32 address);
bool guest_readable(u32 address, u32 size);
bool guest_writable(u32 address, u32 size);
void memory_start();

u64 call_words(u32 function, const u32 *words, int count);
template <class... A> u64 call(u32 function, A... a) {
    u32 words[] = {u32(a)..., 0};
    return call_words(function, words, sizeof...(a));
}
// The same for a method: the object goes in a register
u64 call_words(u32 function, const u32 *words, int count, u32 self);
template <class... A> u64 call_method(u32 function, u32 self, A... a) {
    u32 words[] = {u32(a)..., 0};
    return call_words(function, words, sizeof...(a), self);
}
void thread_start(u32 stack_size);
void thread_end();
void faults_start();
extern u32 exception_filter;
void image_load(const char *path, u32 &entry);
u32 guest_function(u32 original);        // where the function at this address of the original is now
void selftest();
std::string where(u32 address);         // name of the original function
void raise(u32 code, u32 flags, u32 count, const u32 *info);
void unwind(u32 target, u32 record, u32 value);
[[noreturn]] void stop(const char *format, ...);
void note(const char *format, ...);     // written with KOTOR_LOG=1
extern bool logging;

// Imports. A handler reads its arguments from the program's stack and removes them.
using Handler = void (*)(Guest &);
struct Import { const char *name; Handler handler; };
struct Table { Table(const Import *list, size_t count); };
// Functions of the program that a handler takes the place of, by their address in the original
struct Replacement { u32 function; const char *name; Handler handler; };
struct Replacements { Replacements(const Replacement *list, size_t count); };
u32 import_address(const char *name);   // 0 when the runtime does not have it
u32 import_dynamic(const char *name, Handler handler);

template <class T> constexpr u32 guest_bytes = std::is_same_v<T, double> ? 8 : 4;
template <class T> T argument(u32 address) {
    if constexpr (std::is_pointer_v<T>) return reinterpret_cast<T>(uintptr_t(*at<u32>(address)));
    else if constexpr (std::is_floating_point_v<T>) { T v; std::memcpy(&v, at(address), sizeof v); return v; }
    else if constexpr (std::is_signed_v<T>) return T(*at<i32>(address));
    else return T(*at<u32>(address));
}
template <class R, class F, class... A, size_t... I>
void invoke(Guest &g, F f, bool pop, std::index_sequence<I...>) {
    constexpr u32 sizes[] = {guest_bytes<A>..., 0};
    auto offset = [&](size_t n) { u32 o = 4; for (size_t i = 0; i < n; i++) o += sizes[i]; return o; };
    u32 sp = g.esp;
    if constexpr (std::is_void_v<R>) f(argument<A>(sp + offset(I))...);
    else {
        R r = f(argument<A>(sp + offset(I))...);
        if constexpr (std::is_pointer_v<R>) g.eax = low(r); else g.eax = u32(r);
        if constexpr (sizeof(R) == 8 && !std::is_pointer_v<R>) g.edx = u32(u64(r) >> 32);
    }
    g.eip = *at<u32>(sp);
    g.esp = sp + (pop ? offset(sizeof...(A)) : 4);
}
template <class R, class... A> void invoke(Guest &g, R (*f)(A...)) {
    invoke<R, R (*)(A...), A...>(g, f, true, std::index_sequence_for<A...>{});
}
template <auto F> void stdcall(Guest &g) { invoke(g, F); }

// #define EXPORTS { IMPORT(Sleep), ... }: the function is win_Sleep, away from the names of the system
#define IMPORT(name) Import{#name, stdcall<win_##name>}
