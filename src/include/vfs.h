// Fire Loom VFS (Virtual Filesystem)
// Layer POSIX sopra exFAT — usato da CPython per open/read/write/stat
// Tutti i file descriptor POSIX sono implementati in libc_io.c
// Questo header è il punto di riferimento per CPython e moduli Python
#pragma once

#include "libc/unistd.h"
#include "libc/fcntl.h"
#include "libc/dirent.h"
#include "libc/sys/stat.h"
#include "libc/stdio.h"

// La VFS è già implementata interamente in libc_io.c tramite:
// - FILE* table per file descriptor numerici
// - exfat_* per accesso disco
// - Funzioni POSIX: open/close/read/write/lseek/stat/lstat/fstat
//                   opendir/readdir/closedir/scandir
//                   mkdir/rmdir/unlink/rename/access/getcwd/chdir

// Questa macro permette a CPython di sapere se siamo su FireLoom
#define FIRELOOM_OS 1
#define PLATFORM "fireloom"
