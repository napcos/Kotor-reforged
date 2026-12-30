// Memory of the program: one reserved area below 2 GB, divided in pages, with a heap on top.
#include "guest.hpp"
#include <algorithm>
#include <map>
#include <mutex>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {
constexpr u32 START = 0x30000000, END = 0x7ff00000, PAGE = 0x1000;
std::mutex lock;
std::map<u32, u32> unused, taken;       // address to size
struct Block { u32 size, bucket, magic, pad; };
constexpr u32 LIVE = 0x4b4f544f, DEAD = 0x64656164, LARGE = 0xffff;
std::vector<u32> buckets[64];
u32 chunk, chunk_left;

u32 round_up(u32 v, u32 a) { return (v + a - 1) & ~(a - 1); }

void commit(u32 address, u32 size) {
#ifdef _WIN32
    if (!VirtualAlloc(at(address), size, MEM_COMMIT, PAGE_READWRITE)) stop("out of memory");
#else
    (void)address; (void)size;
#endif
}
void discard(u32 address, u32 size) {
#ifdef _WIN32
    VirtualFree(at(address), size, MEM_DECOMMIT);
#else
    madvise(at(address), size, MADV_DONTNEED);
#endif
}

u32 take(u32 size, u32 align) {
    size = round_up(size, PAGE);
    for (auto it = unused.begin(); it != unused.end(); ++it) {
        u32 base = it->first, room = it->second, a = round_up(base, align);
        if (a < base || a - base > room || room - (a - base) < size) continue;
        unused.erase(it);
        if (a > base) unused[base] = a - base;
        if (base + room > a + size) unused[a + size] = base + room - a - size;
        taken[a] = size;
        commit(a, size);
        return a;
    }
    return 0;
}
void give(u32 address) {
    auto it = taken.find(address);
    if (it == taken.end()) return;
    u32 size = it->second;
    taken.erase(it);
    discard(address, size);
    auto next = unused.lower_bound(address);
    if (next != unused.end() && address + size == next->first) { size += next->second; next = unused.erase(next); }
    if (next != unused.begin()) {
        auto before = std::prev(next);
        if (before->first + before->second == address) { before->second += size; return; }
    }
    unused[address] = size;
}

// four sizes for each power of two, from 16 bytes to 64 KB
u32 bucket_of(u32 size, u32 &rounded) {
    size = std::max(size, 16u);
    u32 top = 31 - __builtin_clz(size), step = 1u << (top - 2);
    rounded = round_up(size, step);
    if (rounded & (rounded - 1)) top = 31 - __builtin_clz(rounded); else top = 31 - __builtin_clz(rounded);
    u32 b = (top - 4) * 4 + ((rounded >> (top - 2)) & 3);
    rounded = round_up(rounded, 16);
    return b;
}
Block *block_of(u32 address) { return at<Block>(address - sizeof(Block)); }
}

void memory_start() {
#ifdef _WIN32
    // take what is free: some libraries of the system may already be in this area
    u32 total = 0;
    MEMORY_BASIC_INFORMATION m;
    for (u32 a = START; a < END && VirtualQuery(at(a), &m, sizeof m);) {
        u32 base = round_up(a, 0x10000), end = u32(std::min<u64>(u64(m.BaseAddress) + m.RegionSize, END));
        if (m.State == MEM_FREE && end > base && VirtualAlloc(at(base), end - base, MEM_RESERVE, PAGE_READWRITE)) { unused[base] = end - base; total += end - base; }
        a = end;
    }
    note("%u MB for the game", total >> 20);
    if (total < 512u << 20) stop("too little free memory below 2 GB");
#else
    void *p = mmap(at(START), END - START, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (p != at(START)) stop("the memory area of the game is in use");
    unused[START] = END - START;
#endif
}

u32 pages_alloc(u32 size, u32 align) { std::lock_guard<std::mutex> l(lock); return take(size, align); }
void pages_free(u32 address) { std::lock_guard<std::mutex> l(lock); give(address); }
u32 pages_size(u32 address) {
    std::lock_guard<std::mutex> l(lock);
    auto it = taken.upper_bound(address);
    if (it == taken.begin()) return 0;
    --it;
    return address < it->first + it->second ? it->first + it->second - address : 0;
}

u32 guest_alloc(u32 size) {
    std::lock_guard<std::mutex> l(lock);
    if (size > 0x7000000 * 8u) return 0;
    u32 bucket = LARGE, rounded = size, p;
    if (size <= 0x10000) {
        bucket = bucket_of(size, rounded);
        if (!buckets[bucket].empty()) {
            p = buckets[bucket].back();
            buckets[bucket].pop_back();
        } else {
            u32 need = rounded + sizeof(Block);
            if (chunk_left < need) {
                chunk = take(0x400000, PAGE);
                chunk_left = chunk ? 0x400000 : 0;
                if (!chunk) return 0;
            }
            p = chunk + sizeof(Block); chunk += need; chunk_left -= need;
        }
    } else {
        p = take(size + sizeof(Block), PAGE);
        if (!p) return 0;
        p += sizeof(Block);
    }
    *block_of(p) = {size, bucket, LIVE, 0};
    std::memset(at(p), 0, bucket == LARGE ? 0 : rounded);
    return p;
}
void guest_free(u32 address) {
    if (!address) return;
    std::lock_guard<std::mutex> l(lock);
    Block *b = block_of(address);
    if (b->magic != LIVE) { note("free of %x, which is not allocated", address); return; }
    b->magic = DEAD;
    if (b->bucket == LARGE) give(address - sizeof(Block)); else buckets[b->bucket].push_back(address);
}
u32 guest_size(u32 address) { Block *b = block_of(address); return b->magic == LIVE ? b->size : 0xffffffff; }

bool guest_readable(u32 a, u32 n) {
    if (!a || a + n < a) return false;
    u32 e = a + n;
    if (a >= 0x400000 && e <= 0x401000) return true;
    if (a >= 0x73d000 && e <= 0x836000) return true;
    if (a >= 0x10000000 && e <= 0x20010000) return true;
    if (a < START || e > END) return false;
    while (n) { u32 s = pages_size(a); if (!s) return false; if (s >= n) return true; a += s; n -= s; }
    return true;
}
bool guest_writable(u32 a, u32 n) { return guest_readable(a, n) && !(a >= 0x10000000 && a < 0x20010000) && !(a < 0x78d000); }

u32 low(const void *p) {
    if (uintptr_t(p) >> 32) stop("the address %p does not fit in the program", p);
    return u32(uintptr_t(p));
}
