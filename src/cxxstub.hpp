#pragma once
#include <stddef.h>

// Must match the language’s replaceable allocation functions (NOT noexcept)
void *operator new(size_t size);
void *operator new[](size_t size);

void operator delete(void *p) noexcept;
void operator delete(void *p, size_t) noexcept;
void operator delete[](void *p) noexcept;
void operator delete[](void *p, size_t) noexcept;

inline void *operator new(size_t, void *p) noexcept { return p; }
inline void *operator new[](size_t, void *p) noexcept { return p; }
inline void operator delete(void *, void *) noexcept {}
inline void operator delete[](void *, void *) noexcept {}
