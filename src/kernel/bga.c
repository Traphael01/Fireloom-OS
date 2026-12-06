// Driver Bochs Graphics Adapter (BGA) - vedi bga.h.
#include "bga.h"
#include "io.h"
#include "paging.h"

#define BGA_PORT_IDX 0x1CEu
#define BGA_PORT_DAT 0x1CFu

#define BGA_REG_ID    0
#define BGA_REG_XRES  1
#define BGA_REG_YRES  2
#define BGA_REG_BPP   3
#define BGA_REG_EN    4

#define BGA_EN_ENABLE 0x01u
#define BGA_EN_LFB    0x40u

#define BGA_ID_MIN 0xB0C0u
#define BGA_ID_MAX 0xB0C5u

#define PCI_ADDR 0xCF8u
#define PCI_DATA 0xCFCu
#define BGA_PCI_VEN 0x1234u
#define BGA_PCI_DEV 0x1111u

static uint32_t bga_pci_cfg(uint8_t bus, uint8_t dev, uint8_t fun,
                            uint8_t off)
{
    outl(PCI_ADDR, 0x80000000u | ((uint32_t)bus << 16) |
                   ((uint32_t)dev << 11) | ((uint32_t)fun << 8) | off);
    return inl(PCI_DATA);
}

static void bga_reg_write(uint16_t reg, uint16_t val)
{
    outw(BGA_PORT_IDX, reg);
    outw(BGA_PORT_DAT, val);
}

static uint16_t bga_reg_read(uint16_t reg)
{
    outw(BGA_PORT_IDX, reg);
    return inw(BGA_PORT_DAT);
}

// Trova il BGA su bus 0 (QEMU/VBox lo mettono li'). Ritorna true e
// riempie bus/dev se vendor:device = 1234:1111.
static bool bga_find_pci(uint8_t *bus_out, uint8_t *dev_out)
{
    for (uint8_t dev = 0; dev < 32; dev++)
    {
        uint32_t id = bga_pci_cfg(0, dev, 0, 0);
        if ((id & 0xFFFFu) == BGA_PCI_VEN &&
            ((id >> 16) & 0xFFFFu) == BGA_PCI_DEV)
        {
            if (bus_out) *bus_out = 0;
            if (dev_out) *dev_out = dev;
            return true;
        }
    }
    return false;
}

bool bga_detect(uint64_t *vram_bytes, uint64_t *lfb_phys)
{
    uint8_t bus = 0, dev = 0;
    if (!bga_find_pci(&bus, &dev))
        return false;
    // ID DISPI valido? Se le porte non esistono si legge spazzatura.
    uint16_t id = bga_reg_read(BGA_REG_ID);
    if (id < BGA_ID_MIN || id > BGA_ID_MAX)
        return false;
    // BAR0 = LFB (32 bit, prefetchable di solito a 0xE0000000).
    uint32_t bar0 = bga_pci_cfg(bus, dev, 0, 0x10);
    uint64_t lfb = (uint64_t)(bar0 & 0xFFFFFFF0u);
    if (lfb == 0)
        return false;
    // Dimensione VRAM via probe BAR (scrivi tutti 1, leggi, ripristina).
    outl(PCI_ADDR, 0x80000000u | ((uint32_t)bus << 16) |
                   ((uint32_t)dev << 11) | 0x10);
    outl(PCI_DATA, 0xFFFFFFFFu);
    uint32_t sz = bga_pci_cfg(bus, dev, 0, 0x10);
    outl(PCI_ADDR, 0x80000000u | ((uint32_t)bus << 16) |
                   ((uint32_t)dev << 11) | 0x10);
    outl(PCI_DATA, bar0);
    uint64_t vram = 0;
    if ((sz & 0xFFFFFFF0u) != 0)
        vram = (~(uint64_t)(sz & 0xFFFFFFF0u) + 1u) & 0xFFFFFFFFu;
    if (vram == 0)
        vram = 16u * 1024u * 1024u; // fallback: default QEMU
    if (vram_bytes) *vram_bytes = vram;
    if (lfb_phys) *lfb_phys = lfb;
    return true;
}

bool bga_set_mode(uint32_t w, uint32_t h)
{
    // Sanity rigide: il BGA accetta quasi tutto, ma noi vogliamo modi
    // sensati dentro la VRAM rilevata (32bpp).
    if (w < 320 || w > 8192 || h < 200 || h > 8192)
        return false;
    uint64_t vram = 0, lfb = 0;
    if (!bga_detect(&vram, &lfb))
        return false;
    uint64_t need = (uint64_t)w * (uint64_t)h * 4u;
    if (need == 0 || need > vram)
        return false;
    if (w > 0xFFFFu || h > 0xFFFFu)
        return false;
    // Sequenza VBE: spegni, programma, riaccendi con LFB (senza
    // no-clear: la VRAM riparte pulita, niente spazzatura).
    bga_reg_write(BGA_REG_EN, 0);
    bga_reg_write(BGA_REG_XRES, (uint16_t)w);
    bga_reg_write(BGA_REG_YRES, (uint16_t)h);
    bga_reg_write(BGA_REG_BPP, 32);
    bga_reg_write(BGA_REG_EN, BGA_EN_ENABLE | BGA_EN_LFB);
    return true;
}
