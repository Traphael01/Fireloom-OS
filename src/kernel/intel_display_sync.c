// Sincronizzazione vblank e page flip prudente per Intel Alder Lake.
// Mantiene risoluzione e modo colore del firmware; se GGTT/plane non sono
// compatibili, il framebuffer generico continua a funzionare senza flip.
#include "intel_display_sync.h"
#include "framebuffer.h"
#include "paging.h"
#include "io.h"
#include "scheduler.h"
#include "malloc.h"
#include "string.h"
#include <stdint.h>

#define PCI_CONFIG_ADDR 0xCF8u
#define PCI_CONFIG_DATA 0xCFCu
#define INTEL_VENDOR_ID 0x8086u
#define PCI_CLASS_DISPLAY 0x03u

#define INTEL_MMIO_MAP_SIZE (16u * 1024u * 1024u)
#define INTEL_GTT_ALIAS_OFFSET (8u * 1024u * 1024u)
#define INTEL_GTT_ALIAS_SIZE (8u * 1024u * 1024u)
#define GTT_PAGE_SIZE 4096u
#define GTT_ENTRY_COUNT (INTEL_GTT_ALIAS_SIZE / sizeof(uint64_t))
#define GTT_SCAN_START 0xF0000000u
#define GTT_SCAN_END   0x80000000u
#define PIPE_COUNT 3u
#define PIPE_STRIDE 0x1000u
#define PIPE_A_BASE 0x70000u
#define REG_PIPE_CONF 0x00008u
#define REG_PIPE_DSL  0x00000u
#define PIPE_SRC_A    0x6001Cu
#define PLANE_CTL_A   0x70180u
#define PLANE_STRIDE_A 0x70188u
#define PLANE_SURF_A  0x7019Cu
#define PLANE_SURFLIVE_A 0x701ACu
#define PIPE_CONF_ENABLE (1u << 31)
#define PIPE_CONF_ACTIVE (1u << 30)
#define PIPE_LINE_MASK 0x00001FFFu
#define PLANE_ENABLE (1u << 31)
#define PLANE_FORMAT_MASK (0xFu << 24)
#define PLANE_FORMAT_XRGB8888 (4u << 24)
#define PLANE_TILED_MASK (7u << 10)
#define PLANE_DECOMPRESS_MASK ((1u << 15) | (1u << 4))
#define GGTT_PTE_VALID 1ull
#define GGTT_PTE_PHYS_MASK 0x000FFFFFFFFFF000ull

static volatile uint8_t *intel_mmio;
static uint32_t active_pipe_base;
static uint32_t active_height;
static uint64_t wait_cycles;
static uint64_t successful_waits;
static uint64_t wait_timeouts;
static uint32_t intel_device_id;
static volatile uint64_t *ggtt_ptes;
static uint32_t *flip_surfaces[2];
static uint32_t flip_surface_gtt[2];
static uint32_t plane_surface_reg;
static uint32_t plane_live_reg;
static uint32_t active_surface;
static bool page_flip_ready;

static uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fun,
                           uint8_t offset)
{
    uint32_t address = 0x80000000u | ((uint32_t)bus << 16) |
                       ((uint32_t)dev << 11) | ((uint32_t)fun << 8) |
                       ((uint32_t)offset & 0xFCu);
    outl(PCI_CONFIG_ADDR, address);
    return inl(PCI_CONFIG_DATA);
}

static bool intel_find_mmio(uint64_t *base_out)
{
    // La grafica integrata dei PC Intel e' normalmente 00:02.0; scandiamo
    // comunque tutto il bus 0 per non dipendere da quel solo indirizzo.
    for (uint8_t dev = 0; dev < 32; ++dev) {
        uint32_t id0 = pci_read32(0, dev, 0, 0x00);
        if ((id0 & 0xFFFFu) == 0xFFFFu)
            continue;
        uint32_t class0 = pci_read32(0, dev, 0, 0x08);
        if ((id0 & 0xFFFFu) != INTEL_VENDOR_ID ||
            ((class0 >> 24) & 0xFFu) != PCI_CLASS_DISPLAY)
            continue;

        uint32_t bar_lo = pci_read32(0, dev, 0, 0x10);
        if (bar_lo == 0 || bar_lo == 0xFFFFFFFFu || (bar_lo & 1u))
            continue;
        uint64_t base = (uint64_t)(bar_lo & ~0xFu);
        if (((bar_lo >> 1) & 3u) == 2u)
            base |= (uint64_t)pci_read32(0, dev, 0, 0x14) << 32;
        if (base == 0)
            continue;
        *base_out = base;
        intel_device_id = (id0 >> 16) & 0xFFFFu;
        return true;
    }
    return false;
}

bool intel_display_sync_init(void)
{
    uint64_t mmio_phys = 0;
    intel_mmio = 0;
    active_pipe_base = 0;
    active_height = 0;
    if (!fb.ready || !intel_find_mmio(&mmio_phys))
        return false;

    if (!paging_is_low(mmio_phys, INTEL_MMIO_MAP_SIZE))
        paging_map_range(mmio_phys, INTEL_MMIO_MAP_SIZE);
    intel_mmio = (volatile uint8_t *)(uintptr_t)mmio_phys;

    for (uint32_t pipe = 0; pipe < PIPE_COUNT; ++pipe) {
        uint32_t base = PIPE_A_BASE + pipe * PIPE_STRIDE;
        volatile uint32_t *conf = (volatile uint32_t *)(intel_mmio + base +
                                                        REG_PIPE_CONF);
        uint32_t state = *conf;
        if ((state & (PIPE_CONF_ENABLE | PIPE_CONF_ACTIVE)) !=
            (PIPE_CONF_ENABLE | PIPE_CONF_ACTIVE))
            continue;

        // PIPESRC conserva la dimensione attiva del pipe scelta dal firmware.
        // Accettiamo solo valori plausibili e coerenti col framebuffer che
        // GRUB ci ha passato: se c'e' scaling, restiamo sul percorso normale.
        // PIPESRC vive nel blocco 0x60000, mentre PIPECONF/PIPEDSL vivono
        // nel blocco 0x70000. Non aggiungere quindi PIPE_SRC_A a `base`:
        // quello leggeva un registro MMIO senza relazione con la risoluzione.
        volatile uint32_t *src = (volatile uint32_t *)(intel_mmio +
                                      PIPE_SRC_A + pipe * PIPE_STRIDE);
        uint32_t height = (*src & 0xFFFFu) + 1u;
        if (height < 200 || height > 8192 || height != fb.height)
            continue;

        active_pipe_base = base;
        active_height = height;
        wait_cycles = sched_tsc_per_tick(0) * 8u; // circa 27 ms, con fallback
        if (wait_cycles < 1000000ull)
            wait_cycles = 1000000ull;
        successful_waits = 0;
        wait_timeouts = 0;
        return true;
    }

    intel_mmio = 0;
    return false;
}

static bool ggtt_range_free(uint32_t first_page, uint32_t page_count)
{
    if (!ggtt_ptes || page_count == 0 || first_page >= GTT_ENTRY_COUNT ||
        page_count > GTT_ENTRY_COUNT - first_page)
        return false;
    for (uint32_t i = 0; i < page_count; ++i)
        if (ggtt_ptes[first_page + i] & GGTT_PTE_VALID)
            return false;
    return true;
}

static bool ggtt_find_run(uint32_t page_count, uint32_t *first_out)
{
    uint32_t cursor = GTT_SCAN_START / GTT_PAGE_SIZE;
    uint32_t floor = GTT_SCAN_END / GTT_PAGE_SIZE;
    while (cursor >= floor + page_count) {
        uint32_t candidate = cursor - page_count;
        if (ggtt_range_free(candidate, page_count)) {
            *first_out = candidate;
            return true;
        }
        cursor = candidate;
    }
    return false;
}

static bool ggtt_map_linear(uint32_t first_page, uint32_t *buffer,
                            uint32_t page_count)
{
    uintptr_t base = (uintptr_t)buffer;
    if ((base & (GTT_PAGE_SIZE - 1u)) || base >= 0x100000000ull ||
        (uint64_t)base + (uint64_t)page_count * GTT_PAGE_SIZE >
            0x100000000ull || !ggtt_range_free(first_page, page_count))
        return false;

    for (uint32_t i = 0; i < page_count; ++i) {
        uint64_t pte = ((uint64_t)base + (uint64_t)i * GTT_PAGE_SIZE) |
                       GGTT_PTE_VALID;
        ggtt_ptes[first_page + i] = pte;
        // Alder Lake exposes an uncached PTE write alias; read back every
        // entry before allowing the display plane to reference it.
        if (ggtt_ptes[first_page + i] != pte)
            return false;
    }
    return true;
}

bool intel_display_flip_init(void)
{
    page_flip_ready = false;
    if (!intel_mmio || !fb.ready || fb.pitch % 64u != 0)
        return false;

    ggtt_ptes = (volatile uint64_t *)(intel_mmio + INTEL_GTT_ALIAS_OFFSET);
    uint32_t pipe = (active_pipe_base - PIPE_A_BASE) / PIPE_STRIDE;
    uint32_t pipe_base = PIPE_A_BASE + pipe * PIPE_STRIDE;
    plane_surface_reg = pipe_base + PLANE_SURF_A;
    plane_live_reg = pipe_base + PLANE_SURFLIVE_A;

    uint32_t ctl = *(volatile uint32_t *)(intel_mmio + pipe_base + PLANE_CTL_A);
    uint32_t stride = *(volatile uint32_t *)(intel_mmio + pipe_base +
                                              PLANE_STRIDE_A);
    uint32_t surf = *(volatile uint32_t *)(intel_mmio + plane_surface_reg);
    uint32_t live = *(volatile uint32_t *)(intel_mmio + plane_live_reg);
    uint32_t src = *(volatile uint32_t *)(intel_mmio + PIPE_SRC_A +
                                          pipe * PIPE_STRIDE);
    uint32_t width = (src >> 16) + 1u;
    uint32_t height = (src & 0xFFFFu) + 1u;
    uint32_t surf_gtt = surf & 0xFFFFF000u;

    // Leave firmware scanout intact unless it is an uncompressed, linear,
    // unrotated 32-bit plane with exactly the same dimensions and stride.
    if (!(ctl & PLANE_ENABLE) ||
        (ctl & PLANE_FORMAT_MASK) != PLANE_FORMAT_XRGB8888 ||
        (ctl & PLANE_TILED_MASK) != 0 || (ctl & PLANE_DECOMPRESS_MASK) != 0 ||
        (ctl & 3u) != 0 || width != fb.width || height != fb.height ||
        stride != fb.pitch / 64u || (live & 0xFFFFF000u) != surf_gtt ||
        surf_gtt / GTT_PAGE_SIZE >= GTT_ENTRY_COUNT)
        return false;

    uint64_t bytes64 = (uint64_t)fb.pitch * fb.height;
    if (bytes64 == 0 || bytes64 > 64ull * 1024ull * 1024ull)
        return false;
    uint32_t bytes = (uint32_t)bytes64;
    uint32_t pages = (bytes + GTT_PAGE_SIZE - 1u) / GTT_PAGE_SIZE;
    uint64_t front_phys = (uint64_t)(uintptr_t)fb.addr & GGTT_PTE_PHYS_MASK;
    if (pages > GTT_ENTRY_COUNT - surf_gtt / GTT_PAGE_SIZE)
        return false;
    for (uint32_t i = 0; i < pages; ++i) {
        uint64_t pte = ggtt_ptes[surf_gtt / GTT_PAGE_SIZE + i];
        if (!(pte & GGTT_PTE_VALID) ||
            (pte & GGTT_PTE_PHYS_MASK) !=
                (front_phys + (uint64_t)i * GTT_PAGE_SIZE))
            return false;
    }
    uint32_t *raw[2];
    for (unsigned int i = 0; i < 2; ++i) {
        raw[i] = malloc(bytes + GTT_PAGE_SIZE - 1u);
        if (!raw[i]) return false;
        flip_surfaces[i] = (uint32_t *)(((uintptr_t)raw[i] +
                              GTT_PAGE_SIZE - 1u) &
                              ~(uintptr_t)(GTT_PAGE_SIZE - 1u));
    }

    uint32_t run;
    if (!ggtt_find_run(pages * 2u, &run)) return false;
    if (!ggtt_map_linear(run, flip_surfaces[0], pages) ||
        !ggtt_map_linear(run + pages, flip_surfaces[1], pages))
        return false;

    for (uint32_t y = 0; y < fb.height; ++y) {
        const uint8_t *src_row = (const uint8_t *)fb.addr + (size_t)y * fb.pitch;
        memcpy((uint8_t *)flip_surfaces[0] + (size_t)y * fb.pitch,
               src_row, fb.pitch);
        memcpy((uint8_t *)flip_surfaces[1] + (size_t)y * fb.pitch,
               src_row, fb.pitch);
    }
    flip_surface_gtt[0] = run * GTT_PAGE_SIZE;
    flip_surface_gtt[1] = (run + pages) * GTT_PAGE_SIZE;
    // Neither off-screen surface is active until the first confirmed flip.
    active_surface = 2u;
    page_flip_ready = true;
    return true;
}

bool intel_display_flip_active(void)
{
    return page_flip_ready;
}

uint32_t *intel_display_flip_present(const uint32_t *src, uint32_t src_pitch)
{
    if (!page_flip_ready || !src || src_pitch < fb.width * 4u)
        return 0;

    uint32_t live = *(volatile uint32_t *)(intel_mmio + plane_live_reg) &
                    0xFFFFF000u;
    if (live == flip_surface_gtt[0]) active_surface = 0;
    else if (live == flip_surface_gtt[1]) active_surface = 1;

    uint32_t next = active_surface < 2u ? (active_surface ^ 1u) : 1u;
    uint32_t *dst = flip_surfaces[next];
    for (uint32_t y = 0; y < fb.height; ++y)
        memcpy((uint8_t *)dst + (size_t)y * fb.pitch,
               (const uint8_t *)src + (size_t)y * src_pitch,
               (size_t)fb.width * sizeof(uint32_t));

    if (!intel_display_sync_wait_vblank())
        return fb.addr;
    *(volatile uint32_t *)(intel_mmio + plane_surface_reg) =
        flip_surface_gtt[next];
    __asm__ volatile("sfence" ::: "memory");

    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    uint64_t start = ((uint64_t)hi << 32) | lo;
    uint64_t limit = wait_cycles * 4u;
    do {
        live = *(volatile uint32_t *)(intel_mmio + plane_live_reg) &
               0xFFFFF000u;
        if (live == flip_surface_gtt[next]) {
            active_surface = next;
            return flip_surfaces[next];
        }
        __asm__ volatile("pause");
        __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    } while ((((uint64_t)hi << 32) | lo) - start < limit);

    ++wait_timeouts;
    live = *(volatile uint32_t *)(intel_mmio + plane_live_reg) & 0xFFFFF000u;
    if (live == flip_surface_gtt[next]) {
        active_surface = next;
        return flip_surfaces[next];
    }
    if (active_surface < 2u && live == flip_surface_gtt[active_surface])
        return flip_surfaces[active_surface];
    return fb.addr;
}

bool intel_display_sync_wait_vblank(void)
{
    if (!intel_mmio || !active_pipe_base || !active_height)
        return false;

    volatile uint32_t *line = (volatile uint32_t *)(intel_mmio +
                                                     active_pipe_base +
                                                     REG_PIPE_DSL);
    uint32_t current = *line & PIPE_LINE_MASK;
    if (current >= active_height) {
        ++successful_waits;
        return true;
    }

    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    uint64_t start = ((uint64_t)hi << 32) | lo;
    do {
        current = *line & PIPE_LINE_MASK;
        if (current >= active_height) {
            ++successful_waits;
            return true;
        }
        __asm__ volatile("pause");
        __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    } while ((((uint64_t)hi << 32) | lo) - start < wait_cycles);

    ++wait_timeouts;
    return false;
}

void intel_display_sync_get_status(bool *active, uint32_t *pipe_index,
                                   uint32_t *height, uint64_t *waits,
                                   uint64_t *timeouts)
{
    bool ready = intel_mmio != 0 && active_pipe_base != 0 && active_height != 0;
    if (active) *active = ready;
    if (pipe_index)
        *pipe_index = ready ? (active_pipe_base - PIPE_A_BASE) / PIPE_STRIDE : 0;
    if (height) *height = ready ? active_height : 0;
    if (waits) *waits = successful_waits;
    if (timeouts) *timeouts = wait_timeouts;
}

