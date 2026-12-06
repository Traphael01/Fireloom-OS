#include "python.h"
#include "print.h"
#include "framebuffer.h"

#ifndef HAVE_MICROPY
#define HAVE_MICROPY 0
#endif

#if HAVE_MICROPY

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "keyboard.h"
#include "malloc.h"
#include "scheduler.h"
#include "string.h"
#include "libc/stdio.h"
#include "libc/sys/stat.h"
#include "py/builtin.h"
#include "py/compile.h"
#include "py/lexer.h"
#include "py/mpprint.h"
#include "py/nlr.h"
#include "py/parse.h"
#include "py/repl.h"
#include "py/runtime.h"
#include "py/qstr.h"
#include "py/gc.h"
#include "port/micropython_embed.h"

#define PYTHON_HEAP_SIZE (4 * 1024 * 1024)
#define PYTHON_LINE_SIZE 256
#define PYTHON_SOURCE_SIZE 4096

static uint8_t python_heap[PYTHON_HEAP_SIZE] __attribute__((aligned(8)));
static bool python_ready;

void mp_hal_stdout_tx_str(const char *str)
{
    while (*str)
        print_char(*str++);
}

mp_uint_t mp_hal_stdout_tx_strn(const char *str, size_t len)
{
    for (size_t i = 0; i < len; i++)
        print_char(str[i]);
    return len;
}

// Il port embed recente la fornisce in mphalport.c; i build con sorgenti
// embed vecchi non ce l'hanno. WEAK: vince la strong se c'e', altrimenti
// vale questa. Così compila in entrambi i mondi senza duplicati.
__attribute__((weak)) void mp_hal_stdout_tx_strn_cooked(const char *str, size_t len)
{
    mp_hal_stdout_tx_strn(str, len);
}

int mp_hal_stdin_rx_chr(void)
{
    return keyboard_getchar();
}

mp_import_stat_t mp_import_stat(const char *path)
{
    struct stat info;
    if (stat(path, &info) != 0)
        return MP_IMPORT_STAT_NO_EXIST;
    return S_ISDIR(info.st_mode) ? MP_IMPORT_STAT_DIR : MP_IMPORT_STAT_FILE;
}

void python_init(void)
{
    if (python_ready)
        return;
    mp_embed_init(python_heap, sizeof(python_heap));
    python_ready = true;
}

static void python_exec_repl_line(const char *source, size_t length)
{
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0)
    {
        extern void serial_puts(const char *s);
        serial_puts("PY: lex...");
        mp_lexer_t *lexer = mp_lexer_new_from_str_len(
            MP_QSTR__lt_stdin_gt_, source, length, 0);
        serial_puts("parse...");
        mp_parse_tree_t tree = mp_parse(lexer, MP_PARSE_SINGLE_INPUT);
        serial_puts("compile...");
        mp_obj_t function = mp_compile(&tree, lexer->source_name, true);
        serial_puts("exec...");
        mp_call_function_0(function);
        serial_puts("done\n");
        nlr_pop();
    }
    else
    {
        mp_obj_print_exception(&mp_plat_print, MP_OBJ_FROM_PTR(nlr.ret_val));
    }
}

static size_t python_read_line(char *line, size_t capacity)
{
    size_t length = 0;
    while (1)
    {
        char c = keyboard_getchar();
        if (c == '\n')
        {
            print_char('\n');
            line[length] = '\0';
            return length;
        }
        if (c == '\b')
        {
            if (length > 0)
            {
                length--;
                print_char('\b');
            }
            continue;
        }
        if (length + 1 < capacity)
        {
            line[length++] = c;
            print_char(c);
        }
    }
}

void python_repl(void)
{
    python_init();
    print_str("MicroPython on FireLoom. Type exit to return to the shell.\n");

    char source[PYTHON_SOURCE_SIZE];
    char line[PYTHON_LINE_SIZE];
    size_t source_length = 0;
    bool continuation = false;

    while (1)
    {
        print_str(continuation ? "... " : ">>> ");
        size_t line_length = python_read_line(line, sizeof(line));

        if (!continuation &&
            ((line_length == 4 && memcmp(line, "exit", 4) == 0) ||
             (line_length == 4 && memcmp(line, "quit", 4) == 0)))
            break;

        if (line_length == 0 && source_length == 0)
            continue;

        size_t needed = line_length + (source_length ? 1 : 0);
        if (source_length + needed + 1 > sizeof(source))
        {
            print_str("Python input is too long\n");
            source_length = 0;
            continuation = false;
            continue;
        }

        if (source_length)
            source[source_length++] = '\n';
        memcpy(source + source_length, line, line_length);
        source_length += line_length;
        source[source_length] = '\0';

        if (mp_repl_continue_with_input(source))
        {
            continuation = true;
            continue;
        }

        python_exec_repl_line(source, source_length);
        source_length = 0;
        continuation = false;
    }
}

void python_run_file(const char *path)
{
    if (!path || !*path)
    {
        print_str("Usage: python <file.py>\n");
        return;
    }

    python_init();
    FILE *file = fopen(path, "r");
    if (!file)
    {
        print_str("Python file not found: ");
        print_str(path);
        print_char('\n');
        return;
    }

    char *source = malloc(file->size + 1);
    if (!source)
    {
        fclose(file);
        print_str("Not enough memory to load Python file\n");
        return;
    }

    size_t length = fread(source, 1, file->size, file);
    source[length] = '\0';
    fclose(file);
    int entry_armed = proc_current();
    int pid = proc_spawn(path);
    if (pid >= 0) proc_enter(pid);
    mp_embed_exec_str(source);
    if (pid >= 0) { proc_leave(); proc_exit(pid); }
    // Lo script poteva armare PID senza disarmarli: disinnesca, se no il
    // watchdog avvelena i comandi dopo (OSError a ogni branch oltre ~3s).
    proc_reset_armed(entry_armed);
    free(source);

    // Lo script poteva aprire una GUI TkLoom a tutto schermo: ripristina
    // la console testuale SOLO se ha davvero preso lo schermo, altrimenti
    // gli script testuali (hello.py) si vedrebbero cancellare l'output.
    // (La mainloop Python gia' pulisce il framebuffer e nasconde il cursore,
    // qui resettiamo testo + titlebar.)
    if (gui_screen_was_taken())
    {
        gui_screen_release();
        if (fb_width() && fb_height())
        {
            fb_fill_rect(0, 0, fb_width(), 40, 0x00222244);
            fb_put_str(8, 12, "Fire Loom OS v1.0", 0x00FFFFFF, 0x00222244);
            fb_put_str(fb_width() - 112, 12, "by Traphael01", 0x008888FF, 0x00222244);
        }
        print_clear();
    }
}

void python_run_string(const char *source)
{
    python_init();
    extern void serial_puts(const char *s);
    int entry_armed = proc_current();
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0)
    {
        serial_puts("PYSTR: lex...");
        mp_lexer_t *lex = mp_lexer_new_from_str_len(
            MP_QSTR__lt_stdin_gt_, source, strlen(source), 0);
        serial_puts("parse...");
        mp_parse_tree_t parse_tree = mp_parse(lex, MP_PARSE_FILE_INPUT);
        serial_puts("compile...");
        mp_obj_t module_fun = mp_compile(&parse_tree, lex->source_name, true);
        serial_puts("exec...");
        mp_call_function_0(module_fun);
        serial_puts("done\n");
        // La shell riusa un solo stato MP per ogni riga `py`: se lo script
        // lascia la catena NLR sbilanciata, nlr_pop qui sotto leggerebbe un
        // puntatore morto e triplo-faulta. Ripara sul nostro frame e poi pop.
        if (MP_STATE_THREAD(nlr_top) != &nlr)
        {
            serial_puts("NLR-REPAIR\n");
            MP_STATE_THREAD(nlr_top) = &nlr;
        }
        nlr_pop();
        // Riga `py` che arma PID senza chiuderli (proc_begin senza proc_end):
        // disinnesca, altrimenti il watchdog avvelena le righe dopo.
        proc_reset_armed(entry_armed);
    }
    else
    {
        serial_puts("raised\n");
        mp_obj_print_exception(&mp_plat_print, MP_OBJ_FROM_PTR(nlr.ret_val));
        proc_reset_armed(entry_armed);
    }
}

// Test C diretto di nlr_jump (nlrtest da shell): esclude setjmp/longjmp.
void dbg_nlr_test(void)
{
    extern void serial_puts(const char *s);
    extern void serial_puthex(uint64_t v);
    serial_puts("NLRTEST: gc-fill...");
    for (int i = 0; i < 300000; i++)
    {
        volatile void *p = gc_alloc(32, false);
        (void)p;
        if ((i % 50000) == 0)
        {
            serial_puts("gc@");
            serial_puthex((uint64_t)i);
            serial_puts(" ");
        }
    }
    serial_puts("gc-ok\n");
    print_str("nlrtest fatto (vedi seriale)\n");
}

#else

void python_init(void) {}

void python_repl(void)
{
    print_str("MicroPython is not built in. Run ./micropython/build.sh, then rebuild the kernel.\n");
}

void python_run_file(const char *path)
{
    (void)path;
    python_repl();
}

void python_run_string(const char *source)
{
    (void)source;
    python_repl();
}

#endif
