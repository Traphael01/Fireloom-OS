// Fire Loom Paging Helper - implementazione
#include "paging.h"

#define PTE_PRESENT   (1ull << 0)
#define PTE_RW        (1ull << 1)
#define PTE_PWT       (1ull << 3)
#define PTE_PCD       (1ull << 4)
#define PTE_PS        (1ull << 7)  // pagina 2MB (in una PD) o 1GB (in una PDPT)
#define PTE_PAT_LARGE (1ull << 12) // bit PAT per pagine da 2MB/1GB
#define PAGE_2M       (2ull * 1024ull * 1024ull)
#define IA32_PAT_MSR  0x277u
// Pool di tabelle pagina (PDPT o PD, 4KB l'una) per mappare RAM oltre i 4GB.
// Una PD copre 1GB: 64 bastano ampiamente per BAR PCIe e framebuffer alti.
#define PT_POOL_COUNT 64

// Pool statico in .bss (gia' mappato, sotto i 4GB come il kernel).
static uint64_t pt_pool[PT_POOL_COUNT][512] __attribute__((aligned(4096)));
static int pt_used = 0;

static inline uint64_t read_cr3(void)
{
    uint64_t cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    return cr3;
}

static inline void invlpg_addr(uint64_t vaddr)
{
    __asm__ volatile("invlpg (%0)" :: "r"(vaddr) : "memory");
}

// Prende una tabella vuota dal pool (azzerata). NULL se esaurito.
static uint64_t *pt_alloc(void)
{
    if (pt_used >= PT_POOL_COUNT)
        return NULL;
    uint64_t *t = pt_pool[pt_used++];
    for (int i = 0; i < 512; i++)
        t[i] = 0;
    return t;
}

void paging_map_range(uint64_t phys_addr, uint64_t size)
{
    if (size == 0)
        return;

    uint64_t start = phys_addr & ~(PAGE_2M - 1);
    uint64_t end = (phys_addr + size + PAGE_2M - 1) & ~(PAGE_2M - 1);
    if (end <= start)
        return; // overflow: non mappa nulla piuttosto che il mondo

    // PML4 in identity mapping: indirizzo fisico == virtuale qui, e tutte
    // le tabelle (boot + pool) stanno sotto i 4GB quindi sono dereferenziabili.
    uint64_t pml4 = read_cr3() & ~0xFFFULL;
    if (pml4 == 0)
        return;

    for (uint64_t page = start; page < end; page += PAGE_2M)
    {
        uint64_t pml4i = (page >> 39) & 0x1FF;
        uint64_t pdpti = (page >> 30) & 0x1FF;
        uint64_t pdi   = (page >> 21) & 0x1FF;
        volatile uint64_t *pml4e = (volatile uint64_t *)(pml4 + pml4i * 8);
        if (!(*pml4e & PTE_PRESENT))
        {
            uint64_t *pdpt = pt_alloc();
            if (!pdpt)
                return; // pool esaurito: ci si ferma, niente corruzione
            *pml4e = ((uint64_t)pdpt & ~0xFFFULL) | PTE_PRESENT | PTE_RW;
        }
        volatile uint64_t *pdpt = (volatile uint64_t *)(*pml4e & ~0xFFFULL);
        if (pdpt[pdpti] & PTE_PRESENT)
        {
            if (pdpt[pdpti] & PTE_PS)
                continue; // pagina da 1GB: gia' mappata
        }
        else
        {
            uint64_t *pd = pt_alloc();
            if (!pd)
                return;
            pdpt[pdpti] = ((uint64_t)pd & ~0xFFFULL) | PTE_PRESENT | PTE_RW;
        }
        volatile uint64_t *pd = (volatile uint64_t *)(pdpt[pdpti] & ~0xFFFULL);
        if (pd[pdi] & PTE_PRESENT)
            continue; // pagina 2MB gia' mappata (es. primi 4GB dal boot)
        pd[pdi] = (page & ~(PAGE_2M - 1)) | PTE_PRESENT | PTE_RW | PTE_PS;
        invlpg_addr(page);
    }
}

static bool pat_supported(void)
{
    uint32_t eax = 1, ebx = 0, ecx = 0, edx = 0;
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    return (edx & (1u << 16)) != 0;
}

static bool pat_wc_ready = false;

static void pat_enable_wc(void)
{
    if (pat_wc_ready || !pat_supported()) return;
    uint32_t lo = 0, hi = 0;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(IA32_PAT_MSR));
    // PA1 (bits 8..15 di lo): selettore PAT=0, PCD=0, PWT=1 -> 0x01 (WC)
    lo = (lo & ~0x0000FF00u) | 0x00000100u;
    __asm__ volatile("wrmsr" : : "a"(lo), "d"(hi), "c"(IA32_PAT_MSR) : "memory");
    pat_wc_ready = true;
}

void paging_map_wc(uint64_t phys_addr, uint64_t size)
{
    if (size == 0) return;
    paging_map_range(phys_addr, size);
    pat_enable_wc();
    if (!pat_wc_ready) return;

    uint64_t start = phys_addr & ~(PAGE_2M - 1);
    uint64_t end = (phys_addr + size + PAGE_2M - 1) & ~(PAGE_2M - 1);
    if (end <= start) return;

    uint64_t pml4 = read_cr3() & ~0xFFFULL;
    if (!pml4) return;

    for (uint64_t page = start; page < end; page += PAGE_2M) {
        uint64_t pml4i = (page >> 39) & 0x1FF;
        uint64_t pdpti = (page >> 30) & 0x1FF;
        uint64_t pdi   = (page >> 21) & 0x1FF;
        volatile uint64_t *pml4e = (volatile uint64_t *)(pml4 + pml4i * 8);
        if (!(*pml4e & PTE_PRESENT)) continue;
        volatile uint64_t *pdpt = (volatile uint64_t *)(*pml4e & ~0xFFFULL);
        if (!(pdpt[pdpti] & PTE_PRESENT) || (pdpt[pdpti] & PTE_PS)) continue;
        volatile uint64_t *pd = (volatile uint64_t *)(pdpt[pdpti] & ~0xFFFULL);
        if ((pd[pdi] & (PTE_PRESENT | PTE_PS)) == (PTE_PRESENT | PTE_PS)) {
            uint64_t entry = pd[pdi];
            entry = (entry & ~(PTE_PCD | PTE_PAT_LARGE)) | PTE_PWT;
            pd[pdi] = entry;
            invlpg_addr(page);
        }
    }
}
