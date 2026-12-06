// Fire Loom PCI + Intel VMD ECAM Bus Scanner
#include "pci_scan.h"
#include "io.h"
#include "paging.h"

#define PCI_CONFIG_ADDR 0xCF8u
#define PCI_CONFIG_DATA 0xCFCu
#define VMD_CFGBAR_MAP_SIZE (32u * 1024u * 1024u)

static uint32_t legacy_rd32(uint8_t b, uint8_t d, uint8_t f, uint8_t off)
{
    uint32_t addr = 0x80000000u | ((uint32_t)b << 16) | ((uint32_t)d << 11) |
                    ((uint32_t)f << 8) | ((uint32_t)off & 0xFCu);
    outl(PCI_CONFIG_ADDR, addr);
    return inl(PCI_CONFIG_DATA);
}

static void legacy_wr32(uint8_t b, uint8_t d, uint8_t f, uint8_t off, uint32_t val)
{
    uint32_t addr = 0x80000000u | ((uint32_t)b << 16) | ((uint32_t)d << 11) |
                    ((uint32_t)f << 8) | ((uint32_t)off & 0xFCu);
    outl(PCI_CONFIG_ADDR, addr);
    outl(PCI_CONFIG_DATA, val);
}

static volatile uint32_t *vmd_ecam_ptr(const pci_dev_t *p, uint16_t off)
{
    uint64_t eoff = ((uint64_t)p->bus << 20) | ((uint64_t)p->dev << 15) |
                    ((uint64_t)p->fun << 12) | ((uint64_t)off & 0xFFCu);
    return (volatile uint32_t *)(p->vmd_cfg + eoff);
}

uint32_t pci_dev_rd32(const pci_dev_t *p, uint16_t off)
{
    if (!p) return 0xFFFFFFFFu;
    if (p->vmd_cfg) return *vmd_ecam_ptr(p, off);
    return legacy_rd32(p->bus, p->dev, p->fun, (uint8_t)off);
}

void pci_dev_wr32(const pci_dev_t *p, uint16_t off, uint32_t val)
{
    if (!p) return;
    if (p->vmd_cfg) {
        *vmd_ecam_ptr(p, off) = val;
        return;
    }
    legacy_wr32(p->bus, p->dev, p->fun, (uint8_t)off, val);
}

static void scan_vmd_domain(uint8_t vb, uint8_t vd, uint8_t vf,
                            uint8_t cls, uint8_t sub, uint8_t pif,
                            pci_scan_cb cb)
{
    uint32_t vcmd = legacy_rd32(vb, vd, vf, 0x04);
    legacy_wr32(vb, vd, vf, 0x04, vcmd | (1u << 1) | (1u << 2));

    uint32_t bar0 = legacy_rd32(vb, vd, vf, 0x10);
    if (!bar0 || bar0 == 0xFFFFFFFFu || (bar0 & 1u)) return;
    uint64_t cfgbar = (uint64_t)(bar0 & ~0xFu);
    if (((bar0 >> 1) & 3u) == 2u)
        cfgbar |= (uint64_t)legacy_rd32(vb, vd, vf, 0x14) << 32;
    if (!cfgbar) return;

    paging_map_range(cfgbar, VMD_CFGBAR_MAP_SIZE);
    volatile uint8_t *vmd_cfg = (volatile uint8_t *)(uintptr_t)cfgbar;

    // Assicura che i Root Port PCIe interni al VMD abbiano Mem + BusMaster attivi
    for (uint8_t d = 0; d < 32; ++d) {
        pci_dev_t rp = { 0, d, 0, vmd_cfg };
        uint32_t id = pci_dev_rd32(&rp, 0x00);
        if ((id & 0xFFFFu) == 0xFFFFu) continue;
        uint32_t cc = pci_dev_rd32(&rp, 0x08);
        if (((cc >> 24) & 0xFFu) == 0x06u && ((cc >> 16) & 0xFFu) == 0x04u) {
            uint32_t rc = pci_dev_rd32(&rp, 0x04);
            pci_dev_wr32(&rp, 0x04, rc | (1u << 1) | (1u << 2));
        }
    }

    for (uint8_t b = 0; b < 32; ++b) {
        for (uint8_t d = 0; d < 32; ++d) {
            pci_dev_t p0 = { b, d, 0, vmd_cfg };
            uint32_t id0 = pci_dev_rd32(&p0, 0x00);
            if ((id0 & 0xFFFFu) == 0xFFFFu) continue;
            uint32_t hdr = pci_dev_rd32(&p0, 0x0C);
            uint8_t max_f = ((hdr >> 16) & 0x80u) ? 8u : 1u;
            for (uint8_t f = 0; f < max_f; ++f) {
                pci_dev_t p = { b, d, f, vmd_cfg };
                uint32_t id = pci_dev_rd32(&p, 0x00);
                if ((id & 0xFFFFu) == 0xFFFFu) continue;
                uint32_t cc = pci_dev_rd32(&p, 0x08);
                if (((cc >> 24) & 0xFFu) == cls &&
                    ((cc >> 16) & 0xFFu) == sub &&
                    ((cc >> 8) & 0xFFu) == pif)
                    cb(&p);
            }
        }
    }
}

void pci_scan_class(uint8_t cls, uint8_t sub, uint8_t pif, pci_scan_cb cb)
{
    if (!cb) return;
    for (uint16_t b = 0; b < 256; ++b) {
        for (uint8_t d = 0; d < 32; ++d) {
            uint32_t id0 = legacy_rd32((uint8_t)b, d, 0, 0x00);
            if ((id0 & 0xFFFFu) == 0xFFFFu) continue;
            uint32_t hdr = legacy_rd32((uint8_t)b, d, 0, 0x0C);
            uint8_t max_f = ((hdr >> 16) & 0x80u) ? 8u : 1u;
            for (uint8_t f = 0; f < max_f; ++f) {
                uint32_t id = legacy_rd32((uint8_t)b, d, f, 0x00);
                if ((id & 0xFFFFu) == 0xFFFFu) continue;
                uint32_t cc = legacy_rd32((uint8_t)b, d, f, 0x08);
                uint8_t c = (uint8_t)(cc >> 24);
                uint8_t s = (uint8_t)(cc >> 16);
                uint8_t p = (uint8_t)(cc >> 8);
                if (c == cls && s == sub && p == pif) {
                    pci_dev_t dev = { (uint8_t)b, d, f, NULL };
                    cb(&dev);
                } else if ((id & 0xFFFFu) == 0x8086u && c == 0x01u && s == 0x04u) {
                    scan_vmd_domain((uint8_t)b, d, f, cls, sub, pif, cb);
                }
            }
        }
    }
}
