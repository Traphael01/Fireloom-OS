// Fire Loom sysinfo - vedi sysinfo.h. Zero stime inventate: cio' che non
// si puo' leggere senza driver (uso/temp GPU) resta n/d lato Python.
#include "sysinfo.h"
#include "string.h"
#include "io.h"

// ─── TSC / idle ─────────────────────────────────────────────────────
static inline uint64_t rdtsc_now(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static uint64_t idle_tsc_total = 0; // cicli passati in hlt dall'avvio
static uint64_t usage_last_total = 0;
static uint64_t usage_last_idle = 0;
static bool usage_have_base = false;

void cpu_idle_wait(void)
{
    // I punti di attesa girano con IF=1 (scheduler fa sti); hlt sveglia su
    // IRQ (PIT 300Hz, tastiera subito; USB al massimo dopo un tick).
    uint64_t t0 = rdtsc_now();
    __asm__ volatile("sti; hlt" ::: "memory");
    idle_tsc_total += rdtsc_now() - t0;
}

int cpu_usage_pct(void)
{
    uint64_t total = rdtsc_now();
    uint64_t idle = idle_tsc_total;
    if (!usage_have_base)
    {
        usage_last_total = total;
        usage_last_idle = idle;
        usage_have_base = true;
        return -1;
    }
    uint64_t dt = total - usage_last_total;
    uint64_t di = idle - usage_last_idle;
    usage_last_total = total;
    usage_last_idle = idle;
    if (dt == 0) return -1;
    if (di > dt) di = dt;
    return (int)((dt - di) * 100ull / dt);
}

uint64_t sched_tsc_per_tick(bool *calibrated);
uint64_t sched_tsc_boot(void);

uint64_t cpu_tsc_us(void)
{
    // Microsecondi da boot via TSC (serve timer fine per gli FPS, i tick
    // sono a 300Hz = 3.3ms troppo grossi).
    bool cal = false;
    uint64_t per = sched_tsc_per_tick(&cal);
    if (per == 0) return 0;
    uint64_t hz = per * 300ull; // cicli al secondo
    return (rdtsc_now() - sched_tsc_boot()) * 1000000ull / hz;
}

// ─── CPUID ──────────────────────────────────────────────────────────
static void cpuid_raw(uint32_t leaf, uint32_t sub,
                      uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    uint32_t r0, r1, r2, r3;
    __asm__ volatile("cpuid"
                     : "=a"(r0), "=b"(r1), "=c"(r2), "=d"(r3)
                     : "a"(leaf), "c"(sub));
    if (a) *a = r0;
    if (b) *b = r1;
    if (c) *c = r2;
    if (d) *d = r3;
}

static uint32_t cpuid_max_basic(void)
{
    uint32_t a;
    cpuid_raw(0, 0, &a, NULL, NULL, NULL);
    return a;
}

static uint32_t cpuid_max_ext(void)
{
    uint32_t a;
    cpuid_raw(0x80000000u, 0, &a, NULL, NULL, NULL);
    return a;
}

void cpu_brand(char *out, size_t n)
{
    if (!out || n == 0) return;
    out[0] = '\0';
    if (cpuid_max_ext() < 0x80000004u)
    {
        strncpy(out, "CPU sconosciuta", n - 1);
        out[n - 1] = '\0';
        return;
    }
    char brand[49];
    for (int i = 0; i < 3; i++)
    {
        uint32_t a, b, c, d;
        cpuid_raw(0x80000002u + (uint32_t)i, 0, &a, &b, &c, &d);
        memcpy(brand + i * 16 + 0, &a, 4);
        memcpy(brand + i * 16 + 4, &b, 4);
        memcpy(brand + i * 16 + 8, &c, 4);
        memcpy(brand + i * 16 + 12, &d, 4);
    }
    brand[48] = '\0';
    // Via gli spazi davanti (AMD/Intel riempiono a sinistra).
    const char *p = brand;
    while (*p == ' ') p++;
    strncpy(out, p, n - 1);
    out[n - 1] = '\0';
}

int cpu_cores(void)
{
    // 1) Topologia Intel leaf 0xB (se c'e'): livello type==2 = core.
    if (cpuid_max_basic() >= 0xBu)
    {
        for (uint32_t sub = 0; sub < 4; sub++)
        {
            uint32_t a, b, c;
            cpuid_raw(0xBu, sub, &a, &b, &c, NULL);
            if ((b & 0xFFFFu) == 0) break;
            if (((c >> 8) & 0xFFu) == 2) return (int)(b & 0xFFFFu);
        }
    }
    // 2) 0x80000008 ECX[7:0]+1 (AMD e Intel recenti).
    if (cpuid_max_ext() >= 0x80000008u)
    {
        uint32_t c;
        cpuid_raw(0x80000008u, 0, NULL, NULL, &c, NULL);
        int cores = (int)(c & 0xFFu) + 1;
        if (cores > 0 && cores <= 1024) return cores;
    }
    // 3) HTT legacy: logici/2.
    {
        uint32_t b, d;
        cpuid_raw(1, 0, NULL, &b, NULL, &d);
        if (d & (1u << 28))
        {
            int logical = (int)((b >> 16) & 0xFFu);
            if (logical >= 2) return logical / 2;
            if (logical == 1) return 1;
        }
    }
    return 1;
}

uint64_t sched_tsc_per_tick(bool *calibrated);

uint32_t cpu_mhz(void)
{
    bool cal = false;
    uint64_t per = sched_tsc_per_tick(&cal);
    if (!cal || per == 0) return 0;
    // PIT a 300Hz: cicli al secondo = per_tick * 300.
    return (uint32_t)(per * 300ull / 1000000ull);
}

// ─── Temperatura (solo Intel bare-metal) ────────────────────────────
static inline uint64_t rdmsr_local(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

bool cpu_temp_c(int *out_c)
{
    if (out_c) *out_c = 0;
    uint32_t b, c, d;
    cpuid_raw(0, 0, NULL, &b, &c, &d);
    // Solo GenuineIntel: gli MSR sotto non esistono altrove (#GP!).
    if (b != 0x756E6547u || d != 0x49656E69u || c != 0x6C65746Eu)
        return false;
    uint32_t ecx1;
    cpuid_raw(1, 0, NULL, NULL, &ecx1, NULL);
    if (ecx1 & (1u << 31))
        return false; // hypervisor: temp virtuali fuffa -> n/d
    uint32_t eax6;
    cpuid_raw(6, 0, &eax6, NULL, NULL, NULL);
    if (!(eax6 & (1u << 1)))
        return false; // niente sensore DTS
    uint64_t therm = rdmsr_local(0x19Cu); // IA32_THERM_STATUS
    if (!(therm & (1ull << 31)))
        return false; // lettura non valida
    int delta = (int)((therm >> 16) & 0x7Fu);
    int tjmax = 100; // default Intel client
    uint64_t target = rdmsr_local(0x1A2u); // IA32_TEMPERATURE_TARGET
    int tj = (int)((target >> 16) & 0xFFu);
    if (tj >= 60 && tj <= 120) tjmax = tj;
    if (out_c) *out_c = tjmax - delta;
    return true;
}

// ─── PCI: scheda video ──────────────────────────────────────────────
#define PCI_ADDR 0xCF8u
#define PCI_DATA 0xCFCu

static uint32_t pci_cfg(uint8_t bus, uint8_t dev, uint8_t fun, uint8_t off)
{
    outl(PCI_ADDR, 0x80000000u | ((uint32_t)bus << 16) |
                   ((uint32_t)dev << 11) | ((uint32_t)fun << 8) |
                   ((uint32_t)off & 0xFCu));
    return inl(PCI_DATA);
}

static struct {
    bool done, found;
    uint16_t vendor, device;
    uint8_t bus, dev, fun;
    uint64_t vram;
    char name[64];
} gpu_cache = { false, false, 0, 0, 0, 0, 0, 0, {0} };

static void gpu_name_for(uint16_t vendor, uint16_t device,
                         char *out, size_t n)
{
    // Virtuali note per nome preciso, resto per vendor + ID.
    if (vendor == 0x1234u && device == 0x1111u)
        strncpy(out, "QEMU Standard VGA (Bochs)", n - 1);
    else if (vendor == 0x1AF4u && device == 0x1050u)
        strncpy(out, "VirtIO GPU", n - 1);
    else if (vendor == 0x15ADu)
        strncpy(out, "VMware SVGA", n - 1);
    else if (vendor == 0x80EEu)
        strncpy(out, "VirtualBox Graphics", n - 1);
    else if (vendor == 0x8086u)
        strncpy(out, "Intel Graphics", n - 1);
    else if (vendor == 0x10DEu)
    {
        // Ada: 0x2882 = RTX 4060 desktop, 0x28A0 = 4060 laptop.
        if (device == 0x2882u)
            strncpy(out, "NVIDIA GeForce RTX 4060", n - 1);
        else if (device == 0x28A0u)
            strncpy(out, "NVIDIA GeForce RTX 4060 Laptop", n - 1);
        else
            strncpy(out, "NVIDIA Graphics", n - 1);
    }
    else if (vendor == 0x1002u)
        strncpy(out, "AMD Graphics", n - 1);
    else
    {
        // "PCI VVVV:DDDD".
        static const char h[] = "0123456789ABCDEF";
        char tmp[16] = "PCI ....:....";
        tmp[4] = h[(vendor >> 12) & 0xF]; tmp[5] = h[(vendor >> 8) & 0xF];
        tmp[6] = h[(vendor >> 4) & 0xF]; tmp[7] = h[vendor & 0xF];
        tmp[9] = h[(device >> 12) & 0xF]; tmp[10] = h[(device >> 8) & 0xF];
        tmp[11] = h[(device >> 4) & 0xF]; tmp[12] = h[device & 0xF];
        tmp[13] = '\0';
        strncpy(out, tmp, n - 1);
    }
    out[n - 1] = '\0';
}


static unsigned gpu_priority(uint16_t vendor)
{
    // Mostra prima la GPU discreta se il sistema ne ha una. Intel integrata
    // resta una scelta valida quando e' l'unico adattatore disponibile.
    if (vendor == 0x10DEu || vendor == 0x1002u) return 4;
    if (vendor == 0x1234u || vendor == 0x1AF4u ||
        vendor == 0x15ADu || vendor == 0x80EEu) return 3;
    if (vendor == 0x8086u) return 2;
    return 1;
}

static void gpu_scan_once(void)
{
    if (gpu_cache.done) return;
    gpu_cache.done = true;
    unsigned best_priority = 0;
    for (uint16_t bus = 0; bus < 256; bus++)
    {
        for (uint8_t dev = 0; dev < 32; dev++)
        {
            uint32_t id0 = pci_cfg((uint8_t)bus, dev, 0, 0);
            if ((id0 & 0xFFFFu) == 0xFFFFu) continue; // assente
            uint8_t hdr = (uint8_t)(pci_cfg((uint8_t)bus, dev, 0, 0x0C) >> 16);
            uint8_t nf = (hdr & 0x80u) ? 8 : 1;
            for (uint8_t fun = 0; fun < nf; fun++)
            {
                uint32_t id = pci_cfg((uint8_t)bus, dev, fun, 0);
                if ((id & 0xFFFFu) == 0xFFFFu) continue;
                uint32_t cls = pci_cfg((uint8_t)bus, dev, fun, 0x08);
                if ((cls >> 24) != 0x03u) continue; // non display
                uint16_t vendor = (uint16_t)(id & 0xFFFFu);
                uint16_t device = (uint16_t)(id >> 16);
                unsigned priority = gpu_priority(vendor);
                if (priority <= best_priority) continue;

                best_priority = priority;
                gpu_cache.found = true;
                gpu_cache.vendor = vendor;
                gpu_cache.device = device;
                gpu_cache.bus = (uint8_t)bus;
                gpu_cache.dev = dev;
                gpu_cache.fun = fun;
                gpu_name_for(vendor, device, gpu_cache.name,
                             sizeof(gpu_cache.name));
                // La dimensione di un PCI BAR e' un aperture/MMIO range,
                // non la quantita' di VRAM. Senza driver vendor-specifico
                // riportiamo zero = sconosciuta, mai una stima inventata.
                gpu_cache.vram = 0;
            }
        }
    }
}

bool gpu_info(char *name, size_t n, uint64_t *vram)
{
    gpu_scan_once();
    if (!gpu_cache.found) return false;
    if (name && n)
    {
        strncpy(name, gpu_cache.name, n - 1);
        name[n - 1] = '\0';
    }
    if (vram) *vram = gpu_cache.vram;
    return true;
}

// ─── Disco di sistema ───────────────────────────────────────────────
#include "exfat.h"

extern bool exfat_available;
extern exfat_mount_t global_exfat;
uint32_t exfat_free_clusters(exfat_mount_t *mount);

bool sysdisk_usage(uint64_t *total, uint64_t *used)
{
    if (!exfat_available || !global_exfat.mounted) return false;
    if (global_exfat.cluster_size == 0) return false;
    uint64_t tot = (uint64_t)global_exfat.boot.cluster_count *
                   global_exfat.cluster_size;
    uint64_t fre = (uint64_t)exfat_free_clusters(&global_exfat) *
                   global_exfat.cluster_size;
    if (fre > tot) fre = tot;
    if (total) *total = tot;
    if (used) *used = tot - fre;
    return true;
}
