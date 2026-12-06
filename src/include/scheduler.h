// Fire Loom Task Scheduler - COOPERATIVE
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define SCHEDULER_MAX_TASKS 16
#define TASK_STACK_SIZE (64 * 1024)

typedef enum {
    TASK_DEAD    = 0,
    TASK_READY   = 1,
    TASK_RUNNING = 2,
    TASK_BLOCKED = 3,
} task_state_t;

typedef struct {
    uint64_t     rsp;
    uint8_t     *stack;
    task_state_t state;
    char         name[32];
    uint32_t     id;
    uint32_t     ticks;
    void        (*entry)(void);
} task_t;

extern task_t    tasks[SCHEDULER_MAX_TASKS];
extern uint32_t  current_task;
extern uint32_t  task_count;
extern bool      scheduler_running;

void    scheduler_init(void);
int     scheduler_create(const char *name, void (*entry)(void));
void    scheduler_run_pending(void);   // esegue tutti i task READY in sequenza
void    scheduler_kill(uint32_t id);
void    scheduler_yield(void);
task_t *scheduler_current(void);
void    scheduler_list(void);
void    scheduler_tick(void);
uint64_t scheduler_get_ticks(void);
uint64_t sched_tsc_per_tick(bool *calibrated); // cicli TSC per tick (MHz)
uint64_t sched_tsc_boot(void); // TSC al boot (microsecondi)

// ─── Processi (sicurezza app) ───────────────────────────────────────────────
// Ogni programma .py/.fly gira in flwm con un PID. Il watchdog (hook VM)
// termina l'app che si impalla (niente yield oltre il budget): l'eccezione
// chiude solo la sua finestra, il resto vive. La memoria e' protetta dal
// GC (MemoryError isolato alla finestra dell'app). pid 0 = kernel (mai
// terminabile). Limite reale dichiarato: un loop infinito in C non e'
// interrompibile senza scheduler preemptive (futuro); il watchdog copre
// loop Python e tick troppo lenti.
#define PROC_MAX 32
#define PROC_NAME_LEN 24
#define PROC_HANG_TICKS (3u * 300u)          // 3s senza yield = impallato

typedef enum {
    PROC_DEAD   = 0,
    PROC_RUNNING = 1,
    PROC_KILLED = 2,  // watchdog: vedi kill_reason
} proc_state_t;

typedef enum {
    PROC_KILL_NONE = 0,
    PROC_KILL_HANG = 1, // oltre PROC_HANG_TICKS senza yield
    PROC_KILL_USER = 2, // terminato a mano (task manager)
} proc_kill_t;

typedef struct {
    uint32_t     pid;
    char         name[PROC_NAME_LEN];
    proc_state_t state;
    proc_kill_t  kill_reason;
    uint64_t     t_start;   // tick allo spawn
    uint64_t     last_yield;// ultimo punto di yield (idle/update/redraw/...)
} proc_t;

void     proc_init(void);          // pid 0 = kernel
int      proc_spawn(const char *name); // pid o -1
bool     proc_request_kill(int pid);   // True se registrato (user kill)
bool     proc_info(int slot, uint32_t *pid, const char **name,
                   int *state, int *why); // riga tabella per task manager
void     proc_exit(int pid);                 // marca DEAD
void     proc_kill(int pid, proc_kill_t why); // marca KILLED (dal watchdog)
proc_t  *proc_get(int pid); // cerca per valore PID (slot riusati)
bool     proc_enter_existing(int pid); // arma se RUNNING, False altrimenti
bool     proc_exit_pid(int pid); // chiude un PID preciso (finestra chiusa)
void     proc_enter(int pid);   // arma il watchdog su questo processo
void     proc_leave(void);      // disarma (torna al precedente)
void     proc_reset_armed(int pid); // disinnesco confine shell (vedi .c)
int      proc_current(void);    // pid armato ora, -1 se nessuno
void     proc_yield(void);      // punto di yield: pompa hardware/I-O
void     proc_watchdog_hook(void); // dal MICROPY_VM_HOOK_LOOP
void     proc_list(void);       // stampa tabella (comando shell `ps`)
