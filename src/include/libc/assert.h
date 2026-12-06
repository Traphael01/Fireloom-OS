#pragma once
// Fire Loom assert.h

#ifdef NDEBUG
  #define assert(expr) ((void)0)
#else
  void fl_assert_fail(const char *expr, const char *file, int line, const char *func);
  #define assert(expr) \
    ((expr) ? (void)0 : fl_assert_fail(#expr, __FILE__, __LINE__, __func__))
#endif

#define static_assert _Static_assert
