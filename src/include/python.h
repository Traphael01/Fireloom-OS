#pragma once

#include <stdbool.h>

void python_init(void);
void python_repl(void);
void python_run_file(const char *path);
void python_run_string(const char *source);
void dbg_nlr_test(void);

// Lo schermo e' stato preso dalla GUI TkLoom (begin_frame riuscito)?
// python_run_file ripristina titlebar+console SOLO in quel caso,
// cosi' gli script testuali (hello.py) non cancellano la shell.
bool gui_screen_was_taken(void);
void gui_screen_release(void);
