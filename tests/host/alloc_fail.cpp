#include "alloc_fail.h"

#include <cstdlib>
#include <new>

namespace {

// After n successful allocations, fail until the caller resets the counter.
// A count of -1 disables injection.
long g_allocsLeft = -1;
bool g_allocFailureFired = false;

} // namespace

void setAllocsLeft(long n) { g_allocsLeft = n; }
bool allocFailureFired() { return g_allocFailureFired; }
void clearAllocFailureFired() { g_allocFailureFired = false; }

void* operator new(std::size_t n) {
    if (g_allocsLeft == 0) {
        g_allocFailureFired = true;
        throw std::bad_alloc();
    }
    if (g_allocsLeft > 0) --g_allocsLeft;
    void* p = std::malloc(n ? n : 1);
    if (!p) throw std::bad_alloc();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    try { return operator new(n); } catch (const std::bad_alloc&) { return nullptr; }
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
    return operator new(n, std::nothrow);
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { operator delete(p); }
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { operator delete(p); }
