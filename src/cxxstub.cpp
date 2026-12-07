#include "cxxstub.hpp"

void *operator new(size_t size)
{
    (void)size;
    return nullptr;
}

void *operator new[](size_t size)
{
    (void)size;
    return nullptr;
}

void operator delete(void *p) noexcept { (void)p; }
void operator delete(void *p, size_t) noexcept { (void)p; }
void operator delete[](void *p) noexcept { (void)p; }
void operator delete[](void *p, size_t) noexcept { (void)p; }

extern "C" void __cxa_pure_virtual(void)
{
    for (;;)
        ;
}
