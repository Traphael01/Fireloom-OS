#pragma once

#include "port/mpconfigport_common.h"

// Watchdog processi (definito in src/kernel/scheduler.c).
void proc_watchdog_hook(void);

#define MICROPY_CONFIG_ROM_LEVEL                (MICROPY_CONFIG_ROM_LEVEL_CORE_FEATURES)
#define MICROPY_ENABLE_COMPILER                 (1)
#define MICROPY_ENABLE_GC                       (1)
#define MICROPY_LONGINT_IMPL                    (MICROPY_LONGINT_IMPL_MPZ)
#define MPZ_DIG_SIZE                            (32)
// Float DISABILITATO (v0): l'abilitazione causa hang in mp_obj_new_float;
// riabilitare con viewing + fix dedicato (serve nan + dtoa verificati).
//#define MICROPY_FLOAT_IMPL                      (MICROPY_FLOAT_IMPL_DOUBLE)
// Senza float, via anche il modulo math (altrimenti link fallito).
#define MICROPY_PY_MATH                           (0)
#define MICROPY_PY_GC                           (1)
#define MICROPY_PY_IO                           (0)
#define MICROPY_PY_SYS                          (1)
#define MICROPY_PY_SYS_PATH                     (1)
#define MICROPY_PY_SYS_PATH_ARGV_DEFAULTS       (1)
#define MICROPY_ENABLE_EXTERNAL_IMPORT          (1)
#define MICROPY_READER_POSIX                    (1)
#define MICROPY_HELPER_REPL                     (1)
#define MICROPY_PY_SYS_PLATFORM                 "fireloom"

// Watchdog processi: hang-detection attiva; il check memoria via gc_info
// e' disattivato (sospetto crash: il GC solleva gia' MemoryError da solo
// a heap esaurito, la quota per-app era ridondante).
#define MICROPY_VM_HOOK_LOOP proc_watchdog_hook();
