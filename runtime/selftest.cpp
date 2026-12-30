// KOTOR_TEST=1: checks exceptions with functions of the game itself, once its C library has started.
#include "guest.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
u32 calls, codes[8], leave_esp;
constexpr u32 BACK = 0x2000f100;
void ends(Guest &g, u32 args, u32 value) { g.eip = *at<u32>(g.esp); g.esp += 4 + 4 * args; g.eax = value; }

// the outermost handler of the test: notes what arrives, unwinds to itself and ends the call
void outer(Guest &g) {
    u32 *a = at<u32>(g.esp) + 1, record = a[0], frame = a[1];
    if (at<u32>(record)[1] & 6) return ends(g, 0, 1);
    if (calls < 8) codes[calls++] = at<u32>(record)[0];
    unwind(frame, record, 0);
    g.esp = leave_esp; g.eip = BACK; g.eax = 0x1234;
}
void out_of_memory(Guest &g) { ends(g, 2, 0); raise(0xc0000017, 0, 0, nullptr); }
void check(const char *what, bool good) { fprintf(stderr, "test: %s: %s\n", what, good ? "good" : "WRONG"); if (!good) _Exit(4); }
}

void selftest() {
    static bool done;
    if (done || !getenv("KOTOR_TEST") || !*getenv("KOTOR_TEST")) return;
    done = true;
    Guest before = *guest;
    // __try in the C library around InitializeCriticalSectionAndSpinCount: its filter accepts "out of memory"
    u32 *cached = at<u32>(0x833fcc), old = *cached, section = guest_alloc(24);
    *cached = import_dynamic("test: out of memory", out_of_memory);
    u32 r = u32(call(guest_function(0x705a18), section, 4000));
    *cached = old;
    check("__except", r == 0 && guest->seh == before.seh && guest->esp == before.esp);

    // std::vector::reserve, with a "catch (...) { free; throw; }" inside: once the one element
    // to copy is at a bad address, once the length is over the limit and the library throws
    for (u32 n : {100u, 0x50000000u}) {
        Guest saved = *guest;
        u32 frame = guest->esp - 256, object = guest_alloc(32);
        at<u32>(object)[1] = 16; at<u32>(object)[2] = at<u32>(object)[3] = 20;
        at<u32>(frame)[0] = guest->seh; at<u32>(frame)[1] = import_dynamic("test: outer handler", outer);
        guest->esp = frame - 64; guest->seh = frame;
        // the call below puts its arguments under this point; "this" goes in ecx, which call() sets from the first word
        static u32 thunk = 0;
        if (!thunk) thunk = import_dynamic("test: call with this", [](Guest &g) {
            u32 *a = at<u32>(g.esp); u32 back = a[0], self = a[1], target = a[2], value = a[3];
            leave_esp = g.esp + 4; g.esp += 8; at<u32>(g.esp)[0] = back; at<u32>(g.esp)[1] = value;
            g.ecx = self; g.eip = target;
        });
        calls = 0;
        r = u32(call(thunk, object, guest_function(0x47daa0), n));
        char text[80]; snprintf(text, sizeof text, "C++ exception with %x (code %x)", n, calls ? codes[0] : 0);
        check(text, r == 0x1234 && calls == 1 && codes[0] == (n == 100u ? 0xc0000005 : 0xe06d7363) && guest->seh == frame);
        guest->esp = saved.esp; guest->seh = saved.seh;
        guest_free(object);
    }
    guest_free(section);
    check("stack after the tests", guest->esp == before.esp && guest->host_sp == before.host_sp && guest->frame_esp == before.frame_esp);
}
