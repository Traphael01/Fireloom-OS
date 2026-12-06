// Fire Loom Task Scheduler - COOPERATIVE VERSION
// Niente preemption — i task girano in sequenza quando chiamati
// Il timer esiste solo per contare i tick, non switcha mai
#include "scheduler.h"
#include "malloc.h"
#include "string.h"
#include "print.h"
#include "idt.h"
#include "pic.h"
#include "io.h"

#define PIT_CHANNEL0  0x40
#define PIT_COMMAND   0x43
#define PIT_FREQUENCY 300
#define PIT_DIVISOR   (1193182 / PIT_FREQUENCY)

static void pit_init(void)
{
    outb(PIT_COMMAND,  0x36);
    outb(PIT_CHANNEL0, PIT_DIVISOR & 0xFF);
    outb(PIT_CHANNEL0, (PIT_DIVISOR >> 8) & 0xFF);
}

// ─── Task table ───────────────────────────────────────────────────────────────
task_t   tasks[SCHEDULER_MAX_TASKS];
uint32_t current_task      = 0;
uint32_t task_count        = 0;
static uint32_t next_id    = 1;
bool     scheduler_running = false;

static volatile uint64_t tick_count = 0;

// Fallback se il PIT/PIC e' morto (firmware moderno): si deriva un tick
// approssimativo dal TSC cosi' la GUI a 30Hz e gli `after()` continuano.
// Calibrato sui primi 30 tick PIT quando disponibili, altrimenti stima
// conservativa (3GHz / 300Hz).
static inline uint64_t rdtsc_now(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}
static uint64_t tsc_boot = 0;
static uint64_t tsc_first_tick = 0;
static uint64_t tsc_per_tick = 10000000ull;
static bool tsc_calibrated = false;

uint64_t scheduler_get_ticks(void)
{
    uint64_t t = tick_count;
    if (t != 0)
        return t;
    // Nessun tick PIT ancora visto: stima dal TSC dall'avvio scheduler.
    if (tsc_boot == 0)
        return 0;
    return (rdtsc_now() - tsc_boot) / tsc_per_tick;
}

uint64_t sched_tsc_per_tick(bool *calibrated)
{
    // Cicli TSC per tick PIT (300Hz): per stimare i MHz della CPU.
    if (calibrated) *calibrated = tsc_calibrated;
    return tsc_per_tick;
}

uint64_t sched_tsc_boot(void)
{
    // TSC all'avvio scheduler: per i microsecondi da boot.
    return tsc_boot;
}

// ─── Timer ISR — solo conta i tick, NON fa context switch ───────────────────
// Exported per asm stub
void timer_isr_c(void)
{
    pic_send_eoi(0);
    uint64_t t = ++tick_count;
    if (t == 1)
        tsc_first_tick = rdtsc_now();
    else if (t == 30 && !tsc_calibrated)
    {
        uint64_t dt = rdtsc_now() - tsc_first_tick;
        if (dt > 29)
            tsc_per_tick = dt / 29;
        tsc_calibrated = true;
    }
}

__asm__(
    ".global timer_isr_stub\n"
    "timer_isr_stub:\n"
    "push %rax\n"
    "push %rbx\n"
    "push %rcx\n"
    "push %rdx\n"
    "push %rsi\n"
    "push %rdi\n"
    "push %rbp\n"
    "push %r8\n"
    "push %r9\n"
    "push %r10\n"
    "push %r11\n"
    "push %r12\n"
    "push %r13\n"
    "push %r14\n"
    "push %r15\n"
    // Keep the interrupted stack pointer in a callee-saved register, then
    // align RSP as required by the x86-64 System V ABI before calling C.
    "mov %rsp, %r12\n"
    "and $-16, %rsp\n"
    "call timer_isr_c\n"
    "mov %r12, %rsp\n"
    "pop %r15\n"
    "pop %r14\n"
    "pop %r13\n"
    "pop %r12\n"
    "pop %r11\n"
    "pop %r10\n"
    "pop %r9\n"
    "pop %r8\n"
    "pop %rbp\n"
    "pop %rdi\n"
    "pop %rsi\n"
    "pop %rdx\n"
    "pop %rcx\n"
    "pop %rbx\n"
    "pop %rax\n"
    "iretq\n"
);
extern void timer_isr_stub(void);

// ─── scheduler_init ───────────────────────────────────────────────────────────
void scheduler_init(void)
{
    memset(tasks, 0, sizeof(tasks));
    task_count    = 0;
    current_task  = 0;
    next_id       = 1;
    tick_count    = 0;

    tasks[0].state = TASK_RUNNING;
    tasks[0].id    = 0;
    tasks[0].stack = NULL;
    strncpy(tasks[0].name, "kernel", 31);
    task_count = 1;

    pit_init();
    idt_set_gate(32, (uint64_t)timer_isr_stub, 0x08, 0x8E);
    pic_enable_irq(0);
    scheduler_running = true;
    proc_init(); // pid 0 = kernel
    tsc_boot = rdtsc_now();
    __asm__ volatile("sti");
}

// ─── scheduler_create ─────────────────────────────────────────────────────────
// Crea il task ma NON lo lancia subito — viene eseguito da scheduler_run_pending
int scheduler_create(const char *name, void (*entry)(void))
{
    if (task_count >= SCHEDULER_MAX_TASKS) return -1;

    int slot = -1;
    for (int i = 1; i < SCHEDULER_MAX_TASKS; i++)
        if (tasks[i].state == TASK_DEAD) { slot = i; break; }
    if (slot == -1) return -1;

    task_t *t  = &tasks[slot];
    t->rsp     = 0;
    t->stack   = NULL;  // non serve stack separato, eseguiamo sullo stack kernel
    t->state   = TASK_READY;
    t->id      = next_id++;
    t->ticks   = 0;
    t->entry   = entry;
    strncpy(t->name, name, 31);
    t->name[31] = '\0';
    task_count++;
    return t->id;
}

// ─── scheduler_run_pending: esegue tutti i task READY in sequenza ─────────────
// Chiamato esplicitamente dalla shell dopo scheduler_create
// Ogni task gira a termine, poi passa al prossimo
void scheduler_run_pending(void)
{
    for (int i = 1; i < SCHEDULER_MAX_TASKS; i++)
    {
        if (tasks[i].state == TASK_READY)
        {
            tasks[i].state = TASK_RUNNING;
            current_task   = i;
            tasks[i].entry();
            tasks[i].state = TASK_DEAD;
            if (task_count > 0) task_count--;
        }
    }
    current_task = 0;
    tasks[0].state = TASK_RUNNING;
}

// ─── scheduler_kill ───────────────────────────────────────────────────────────
void scheduler_kill(uint32_t id)
{
    for (int i = 1; i < SCHEDULER_MAX_TASKS; i++)
    {
        if (tasks[i].id == id && tasks[i].state != TASK_DEAD)
        {
            tasks[i].state = TASK_DEAD;
            if (tasks[i].stack) { free(tasks[i].stack); tasks[i].stack = NULL; }
            if (task_count > 0) task_count--;
            return;
        }
    }
}

void scheduler_yield(void)
{
    // In modalità cooperativa, yield non fa nulla —
    // il task finisce e basta
}

task_t *scheduler_current(void) { return &tasks[current_task]; }
void    scheduler_tick(void)    { }

// ─── scheduler_list ───────────────────────────────────────────────────────────
static void uint_to_str(uint32_t n, char *s)
{
    if (!n){s[0]='0';s[1]='\0';return;}
    char t[16]; int i=0;
    while(n){t[i++]='0'+(n%10);n/=10;}
    for(int j=0;j<i;j++)s[j]=t[i-j-1];
    s[i]='\0';
}

void scheduler_list(void)
{
    static const char *sn[]={"dead","ready","running","blocked"};
    char num[16];
    print_str("ID  STATE    TICKS  NAME\n");
    print_str("----------------------------\n");
    for (int i=0; i<SCHEDULER_MAX_TASKS; i++)
    {
        if (tasks[i].state==TASK_DEAD) continue;
        uint_to_str(tasks[i].id,   num); print_str(num); print_str("   ");
        const char *s=sn[tasks[i].state];
        print_str(s);
        for (int p=strlen(s); p<8; p++) print_char(' ');
        uint_to_str(tasks[i].ticks,num); print_str(num); print_str("  ");
        print_str(tasks[i].name); print_char('\n');
    }
}

// ─── Processi (sicurezza app) ───────────────────────────────────────────────
#include "py/obj.h" // mp_raise_OSError per il kill da watchdog

static proc_t procs[PROC_MAX];
static uint32_t proc_next_pid = 1;
static int proc_armed = -1;         // pid sotto watchdog ora
static int proc_prev_stack[8];      // annidamento enter/leave
static int proc_prev_depth = 0;

void proc_init(void)
{
    memset(procs, 0, sizeof(procs));
    procs[0].pid = 0;
    strncpy(procs[0].name, "kernel", PROC_NAME_LEN - 1);
    procs[0].state = PROC_RUNNING;
    proc_next_pid = 1;
    proc_armed = -1;
    proc_prev_depth = 0;
}

int proc_spawn(const char *name)
{
    for (int i = 1; i < PROC_MAX; i++)
    {
        if (procs[i].state == PROC_DEAD)
        {
            procs[i].pid = proc_next_pid++;
            if (name)
            {
                strncpy(procs[i].name, name, PROC_NAME_LEN - 1);
                procs[i].name[PROC_NAME_LEN - 1] = '\0';
            }
            else procs[i].name[0] = '\0';
            procs[i].state = PROC_RUNNING;
            procs[i].kill_reason = PROC_KILL_NONE;
            procs[i].t_start = scheduler_get_ticks();
            procs[i].last_yield = procs[i].t_start;
            return (int)procs[i].pid;
        }
    }
    return -1;
}

void proc_exit(int pid)
{
    proc_t *p = proc_get(pid);
    // Non sovrascrivere KILLED: il motivo resta leggibile da `ps`.
    if (p && pid != 0 && p->state == PROC_RUNNING) p->state = PROC_DEAD;
    if (proc_armed == pid) proc_armed = -1;
}

void proc_kill(int pid, proc_kill_t why)
{
    proc_t *p = proc_get(pid);
    if (p && pid != 0)
    {
        p->state = PROC_KILLED;
        p->kill_reason = why;
    }
}

// Terminazione manuale (task manager): registra KILLED/user. Rifiuta
// kernel, pid sconosciuti/morti e il processo armato ora (te stesso:
// sei tu che premi il tasto). Se il pid armato in futuro e' quello
// ucciso, l'hook solleva e il runner chiude la sua finestra.
bool proc_request_kill(int pid)
{
    if (pid <= 0 || pid == proc_armed) return false;
    proc_t *p = proc_get(pid);
    if (!p || p->state != PROC_RUNNING) return false;
    proc_kill(pid, PROC_KILL_USER);
    return true;
}

// Riga di tabella per il task manager (salta DEAD). False se slot vuoto.
bool proc_info(int slot, uint32_t *pid, const char **name,
               int *state, int *why)
{
    if (slot < 0 || slot >= PROC_MAX) return false;
    if (procs[slot].state == PROC_DEAD) return false;
    if (pid) *pid = procs[slot].pid;
    if (name) *name = procs[slot].name;
    if (state) *state = (int)procs[slot].state;
    if (why) *why = (int)procs[slot].kill_reason;
    return true;
}

proc_t *proc_get(int pid)
{
    // Cerca per valore PID, NON per indice: i PID crescono per sempre
    // (proc_next_pid) mentre gli slot vengono riusati. L'indicizzazione
    // diretta si rompe dopo 32 spawn o al primo riuso di slot.
    if (pid < 0) return NULL;
    for (int i = 0; i < PROC_MAX; i++)
    {
        if (procs[i].state != PROC_DEAD && (int)procs[i].pid == pid)
            return &procs[i];
    }
    return NULL;
}

int proc_current(void) { return proc_armed; }

void proc_enter(int pid)
{
    proc_t *p = proc_get(pid);
    if (!p || p->state != PROC_RUNNING) return;
    if (proc_prev_depth < 8)
        proc_prev_stack[proc_prev_depth++] = proc_armed;
    p->last_yield = scheduler_get_ticks();
    proc_armed = pid;
}

bool proc_enter_existing(int pid)
{
    // Come proc_enter ma dice se ha armato davvero: serve a flwm per
    // avvolgere le callback della finestra nel suo processo. Rifiuta
    // PID morti/uccisi/sconosciuti (la finestra va chiusa, non eseguita).
    proc_t *p = proc_get(pid);
    if (!p || p->state != PROC_RUNNING) return false;
    proc_enter(pid);
    return true;
}

bool proc_exit_pid(int pid)
{
    // Chiude un PID preciso (finestra chiusa / app terminata). Rifiuta
    // il kernel e i PID sconosciuti. Se era armato, disarma.
    if (pid <= 0) return false;
    proc_t *p = proc_get(pid);
    if (!p) return false;
    if (p->state == PROC_RUNNING) p->state = PROC_DEAD;
    else if (p->state == PROC_KILLED) p->state = PROC_DEAD;
    else return false;
    if (proc_armed == pid) proc_leave();
    return true;
}

void proc_leave(void)
{
    if (proc_prev_depth > 0)
        proc_armed = proc_prev_stack[--proc_prev_depth];
    else
        proc_armed = -1;
}

void proc_reset_armed(int pid)
{
    // Disinnesco al confine shell: se uno script ha armato PID senza
    // disarmarli (proc_begin senza proc_end), l'armato resta appeso e
    // dopo ~3s il watchdog spara OSError su QUALSIASI codice successivo
    // (veleno globale: ammazza anche il desktop). Torna all'armato che
    // c'era all'ingresso (di solito -1). Le voci tabella orfane restano
    // visibili e killabili, ma innocue.
    for (int i = 0; i < 10; i++)
    {
        if (proc_armed == pid) break;
        if (proc_armed < 0) break;
        proc_leave();
    }
}

void proc_yield(void)
{
    if (proc_armed < 0) return;
    proc_t *p = proc_get(proc_armed);
    if (p && p->state == PROC_RUNNING)
        p->last_yield = scheduler_get_ticks();
}

// Hook VM (ogni branch): se il processo armato non fa yield da oltre il
// budget o supera la quota GC, solleva un'eccezione Python. Chi esegue
// l'app (load_app, try/except) chiude solo la sua finestra: il resto vive.
// Disarmato = un branch: costo quasi zero.
void proc_watchdog_hook(void)
{
    if (proc_armed < 0) return;
    proc_t *p = proc_get(proc_armed);
    if (!p) { proc_armed = -1; return; }
    if (p->state == PROC_KILLED)
    {
        // Terminato a mano (task manager) mentre era armato o sospeso:
        // solleva cosi' il runner chiude solo la sua finestra.
        // (L'hang sotto fa gia' kill+raise nello stesso passo.)
        proc_armed = -1;
        mp_raise_OSError(125); // ECANCELED: "processo terminato"
        return;
    }
    if (p->state != PROC_RUNNING) { proc_armed = -1; return; }
    uint64_t now = scheduler_get_ticks();
    if (now - p->last_yield > PROC_HANG_TICKS)
    {
        proc_kill(p->pid, PROC_KILL_HANG);
        proc_armed = -1;
        mp_raise_OSError(110); // ETIMEDOUT: "app bloccata, terminata"
        return;
    }
    // Check memoria rimosso (sospetto triple fault): niente gc_info() qui.
    // Il GC solleva comunque MemoryError a heap esaurito.
}

void proc_list(void)
{
    char num[16];
    print_str("PID  STATE    WHY\n");
    print_str("----------------------\n");
    for (int i = 0; i < PROC_MAX; i++)
    {
        if (procs[i].state == PROC_DEAD) continue;
        uint_to_str(procs[i].pid, num); print_str(num); print_str("   ");
        const char *s = (procs[i].state == PROC_RUNNING) ? "run" : "killed";
        print_str(s);
        for (int k = (int)strlen(s); k < 8; k++) print_char(' ');
        if (procs[i].state == PROC_KILLED)
            print_str(procs[i].kill_reason == PROC_KILL_USER ? "user" : "hang");
        print_char('\n');
    }
}
