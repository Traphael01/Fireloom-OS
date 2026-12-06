#pragma once

// The freestanding cross compiler has no libc alloca.h. GCC provides the
// equivalent operation directly, which MicroPython uses for temporary stack
// allocations.
#define alloca(size) __builtin_alloca(size)
