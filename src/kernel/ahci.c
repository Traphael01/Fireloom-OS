// Fire Loom AHCI (SATA) PCI Driver
#include "ahci.h"
#include "ata.h"
#include "io.h"
#include "malloc.h"
#include "paging.h"
#include "pci_scan.h"
#include "string.h"
#include <stdint.h>
#include <stddef.h>

#define AHCI_MAX_PORTS 16
#define AHCI_DMA_SECTORS 128u
#define AHCI_DMA_BYTES (AHCI_DMA_SECTORS * 512u)

#define HBA_GHC        0x04u
#define HBA_IS         0x08u
#define HBA_PI         0x0Cu

#define PORT_BASE(p)   (0x100u + (uint32_t)(p) * 0x80u)
#define PORT_CLB       0x00u
#define PORT_CLBU      0x04u
#define PORT_FB        0x08u
#define PORT_FBU       0x0Cu
#define PORT_IS        0x10u
#define PORT_IE        0x14u
#define PORT_CMD       0x18u
#define PORT_TFD       0x20u
#define PORT_SIG       0x24u
#define PORT_SSTS      0x28u
#define PORT_SERR      0x30u
#define PORT_CI        0x38u

#define PORT_CMD_ST    (1u << 0)
#define PORT_CMD_FRE   (1u << 4)
#define PORT_CMD_FR    (1u << 14)
#define PORT_CMD_CR    (1u << 15)
#define PORT_IS_TFES   (1u << 30)

#define SATA_SIG_ATA   0x00000101u

typedef struct __attribute__((packed)) {
    uint8_t cfl:5;
    uint8_t a:1;
    uint8_t w:1;
    uint8_t p:1;
    uint8_t r:1;
    uint8_t b:1;
    uint8_t c:1;
    uint8_t rsv0:1;
    uint8_t pmp:4;
    uint16_t prdtl;
    volatile uint32_t prdbc;
    uint32_t ctba;
    uint32_t ctbau;
    uint32_t rsv1[4];
} ahci_cmd_hdr_t;

typedef struct __attribute__((packed)) {
    uint32_t dba;
    uint32_t dbau;
    uint32_t rsv0;
    uint32_t dbc;
} ahci_prdt_t;

typedef struct __attribute__((packed)) {
    uint8_t cfis[64];
    uint8_t acmd[16];
    uint8_t rsv[48];
    ahci_prdt_t prdt[1];
} ahci_cmd_tbl_t;

typedef struct __attribute__((packed)) {
    uint8_t fis_type;
    uint8_t pmport:4;
    uint8_t rsv0:3;
    uint8_t c:1;
    uint8_t command;
    uint8_t featurel;
    uint8_t lba0;
    uint8_t lba1;
    uint8_t lba2;
    uint8_t device;
    uint8_t lba3;
    uint8_t lba4;
    uint8_t lba5;
    uint8_t featureh;
    uint8_t countl;
    uint8_t counth;
    uint8_t icc;
    uint8_t control;
    uint8_t rsv1[4];
} fis_reg_h2d_t;

typedef struct {
    volatile uint8_t *abar;
    uint32_t port;
    ahci_cmd_hdr_t *clb;
    uint8_t *fb;
    ahci_cmd_tbl_t *cmd_tbl;
    uint8_t *dma_buf;
    uint64_t sectors;
} ahci_dev_t;

static ahci_dev_t ahci_devs[AHCI_MAX_PORTS];
static int ahci_dev_count = 0;

static inline uint32_t ahci_rd(volatile uint8_t *base, uint32_t off)
{
    return *(const volatile uint32_t *)(base + off);
}

static inline void ahci_wr(volatile uint8_t *base, uint32_t off, uint32_t val)
{
    *(volatile uint32_t *)(base + off) = val;
}

static void *dma_alloc_4k(size_t size)
{
    uintptr_t raw = (uintptr_t)malloc(size + 4096u);
    if (!raw) return NULL;
    uintptr_t aligned = (raw + 4095u) & ~(uintptr_t)4095u;
    memset((void *)aligned, 0, size);
    return (void *)aligned;
}

static bool ahci_port_stop(volatile uint8_t *abar, uint32_t port)
{
    uint32_t pb = PORT_BASE(port);
    uint32_t cmd = ahci_rd(abar, pb + PORT_CMD);
    cmd &= ~(PORT_CMD_ST | PORT_CMD_FRE);
    ahci_wr(abar, pb + PORT_CMD, cmd);
    for (uint32_t i = 0; i < 2000000u; ++i) {
        uint32_t cur = ahci_rd(abar, pb + PORT_CMD);
        if (!(cur & (PORT_CMD_FR | PORT_CMD_CR))) return true;
        __asm__ volatile("pause");
    }
    return false;
}

static void ahci_port_start(volatile uint8_t *abar, uint32_t port)
{
    uint32_t pb = PORT_BASE(port);
    for (uint32_t i = 0; i < 2000000u; ++i) {
        if (!(ahci_rd(abar, pb + PORT_CMD) & PORT_CMD_CR)) break;
        __asm__ volatile("pause");
    }
    uint32_t cmd = ahci_rd(abar, pb + PORT_CMD);
    cmd |= PORT_CMD_FRE;
    ahci_wr(abar, pb + PORT_CMD, cmd);
    cmd |= PORT_CMD_ST;
    ahci_wr(abar, pb + PORT_CMD, cmd);
}

static bool ahci_issue_cmd(ahci_dev_t *dev, uint8_t ata_cmd, uint64_t lba,
                           uint16_t count, bool write, bool dma_bytes_valid)
{
    uint32_t pb = PORT_BASE(dev->port);
    ahci_wr(dev->abar, pb + PORT_IS, 0xFFFFFFFFu);

    for (uint32_t i = 0; i < 2000000u; ++i) {
        if (!(ahci_rd(dev->abar, pb + PORT_TFD) & 0x88u)) break;
        if (i + 1 == 2000000u) return false;
        __asm__ volatile("pause");
    }

    ahci_cmd_hdr_t *hdr = &dev->clb[0];
    memset(hdr, 0, sizeof(*hdr));
    hdr->cfl = sizeof(fis_reg_h2d_t) / 4u;
    hdr->w = write ? 1u : 0u;
    hdr->prdtl = dma_bytes_valid ? 1u : 0u;
    hdr->ctba = (uint32_t)(uintptr_t)dev->cmd_tbl;
    hdr->ctbau = (uint32_t)((uint64_t)(uintptr_t)dev->cmd_tbl >> 32);

    memset(dev->cmd_tbl, 0, sizeof(*dev->cmd_tbl));
    if (dma_bytes_valid) {
        uint32_t bytes = (uint32_t)count * 512u;
        dev->cmd_tbl->prdt[0].dba = (uint32_t)(uintptr_t)dev->dma_buf;
        dev->cmd_tbl->prdt[0].dbau = (uint32_t)((uint64_t)(uintptr_t)dev->dma_buf >> 32);
        dev->cmd_tbl->prdt[0].dbc = (bytes - 1u) | (1u << 31);
    }

    fis_reg_h2d_t *fis = (fis_reg_h2d_t *)dev->cmd_tbl->cfis;
    fis->fis_type = 0x27; // RegH2D
    fis->c = 1;
    fis->command = ata_cmd;
    fis->lba0 = (uint8_t)(lba);
    fis->lba1 = (uint8_t)(lba >> 8);
    fis->lba2 = (uint8_t)(lba >> 16);
    fis->device = (ata_cmd == 0xEC) ? 0u : (1u << 6); // LBA mode
    fis->lba3 = (uint8_t)(lba >> 24);
    fis->lba4 = (uint8_t)(lba >> 32);
    fis->lba5 = (uint8_t)(lba >> 40);
    fis->countl = (uint8_t)(count & 0xFFu);
    fis->counth = (uint8_t)(count >> 8);

    __asm__ volatile("sfence" ::: "memory");
    ahci_wr(dev->abar, pb + PORT_CI, 1u);

    for (uint32_t i = 0; i < 20000000u; ++i) {
        uint32_t ci = ahci_rd(dev->abar, pb + PORT_CI);
        uint32_t is = ahci_rd(dev->abar, pb + PORT_IS);
        if (is & PORT_IS_TFES) return false;
        if (!(ci & 1u)) {
            uint32_t tfd = ahci_rd(dev->abar, pb + PORT_TFD);
            return (tfd & 0x01u) == 0;
        }
        __asm__ volatile("pause");
    }
    return false;
}

static bool ahci_read_cb(void *ctx, uint64_t lba, uint8_t count, uint8_t *buffer)
{
    ahci_dev_t *dev = (ahci_dev_t *)ctx;
    if (!dev || !buffer || count == 0) return false;
    uint32_t rem = count;
    uint64_t cur_lba = lba;
    uint8_t *dst = buffer;
    while (rem > 0) {
        uint16_t chunk = (rem > AHCI_DMA_SECTORS) ? AHCI_DMA_SECTORS : (uint16_t)rem;
        if (!ahci_issue_cmd(dev, 0x25 /* READ DMA EXT */, cur_lba, chunk, false, true))
            return false;
        memcpy(dst, dev->dma_buf, (size_t)chunk * 512u);
        cur_lba += chunk;
        dst += (size_t)chunk * 512u;
        rem -= chunk;
    }
    return true;
}

static bool ahci_write_cb(void *ctx, uint64_t lba, uint8_t count, uint8_t *buffer)
{
    ahci_dev_t *dev = (ahci_dev_t *)ctx;
    if (!dev || !buffer || count == 0) return false;
    uint32_t rem = count;
    uint64_t cur_lba = lba;
    const uint8_t *src = buffer;
    while (rem > 0) {
        uint16_t chunk = (rem > AHCI_DMA_SECTORS) ? AHCI_DMA_SECTORS : (uint16_t)rem;
        memcpy(dev->dma_buf, src, (size_t)chunk * 512u);
        if (!ahci_issue_cmd(dev, 0x35 /* WRITE DMA EXT */, cur_lba, chunk, true, true))
            return false;
        cur_lba += chunk;
        src += (size_t)chunk * 512u;
        rem -= chunk;
    }
    (void)ahci_issue_cmd(dev, 0xEA /* CACHE FLUSH EXT */, 0, 0, false, false);
    return true;
}

static void ahci_copy_model(const uint16_t *ident, char *out, size_t out_sz)
{
    size_t pos = 0;
    for (int i = 0; i < 20 && pos + 2 < out_sz; ++i) {
        uint16_t w = ident[27 + i];
        out[pos++] = (char)(w >> 8);
        out[pos++] = (char)(w & 0xFFu);
    }
    out[pos < out_sz ? pos : out_sz - 1] = '\0';
    while (pos > 0 && out[pos - 1] == ' ') out[--pos] = '\0';
}

static void ahci_probe_controller(const pci_dev_t *pdev)
{
    uint32_t cmd = pci_dev_rd32(pdev, 0x04);
    cmd |= (1u << 1) | (1u << 2); // Memory Space + Bus Master
    pci_dev_wr32(pdev, 0x04, cmd);

    uint32_t bar5 = pci_dev_rd32(pdev, 0x24);
    if (!bar5 || bar5 == 0xFFFFFFFFu || (bar5 & 1u)) return;
    uint64_t abar_phys = (uint64_t)(bar5 & ~0xFu);
    paging_map_range(abar_phys, 0x2000u);
    volatile uint8_t *abar = (volatile uint8_t *)(uintptr_t)abar_phys;

    ahci_wr(abar, HBA_GHC, ahci_rd(abar, HBA_GHC) | (1u << 31)); // AHCI Enable
    uint32_t pi = ahci_rd(abar, HBA_PI);

    for (uint32_t port = 0; port < 32 && ahci_dev_count < AHCI_MAX_PORTS; ++port) {
        if (!(pi & (1u << port))) continue;
        uint32_t pb = PORT_BASE(port);
        uint32_t ssts = ahci_rd(abar, pb + PORT_SSTS);
        if ((ssts & 0x0Fu) != 3u || ((ssts >> 8) & 0x0Fu) != 1u) continue;
        if (ahci_rd(abar, pb + PORT_SIG) != SATA_SIG_ATA) continue;

        if (!ahci_port_stop(abar, port)) continue;

        ahci_dev_t *adev = &ahci_devs[ahci_dev_count];
        memset(adev, 0, sizeof(*adev));
        adev->abar = abar;
        adev->port = port;
        adev->clb = (ahci_cmd_hdr_t *)dma_alloc_4k(4096);
        adev->fb = (uint8_t *)dma_alloc_4k(4096);
        adev->cmd_tbl = (ahci_cmd_tbl_t *)dma_alloc_4k(4096);
        adev->dma_buf = (uint8_t *)dma_alloc_4k(AHCI_DMA_BYTES);
        if (!adev->clb || !adev->fb || !adev->cmd_tbl || !adev->dma_buf) continue;

        ahci_wr(abar, pb + PORT_CLB, (uint32_t)(uintptr_t)adev->clb);
        ahci_wr(abar, pb + PORT_CLBU, 0);
        ahci_wr(abar, pb + PORT_FB, (uint32_t)(uintptr_t)adev->fb);
        ahci_wr(abar, pb + PORT_FBU, 0);
        ahci_wr(abar, pb + PORT_IE, 0);
        ahci_wr(abar, pb + PORT_SERR, 0xFFFFFFFFu);
        ahci_wr(abar, pb + PORT_IS, 0xFFFFFFFFu);
        ahci_port_start(abar, port);

        if (!ahci_issue_cmd(adev, 0xEC /* IDENTIFY */, 0, 1, false, true)) {
            ahci_port_stop(abar, port);
            continue;
        }

        const uint16_t *ident = (const uint16_t *)adev->dma_buf;
        uint64_t sectors = 0;
        if (ident[83] & (1u << 10)) {
            sectors = (uint64_t)ident[100] |
                      ((uint64_t)ident[101] << 16) |
                      ((uint64_t)ident[102] << 32) |
                      ((uint64_t)ident[103] << 48);
        } else {
            sectors = (uint64_t)ident[60] | ((uint64_t)ident[61] << 16);
        }
        if (!sectors) continue;

        adev->sectors = sectors;
        ata_drive_t info;
        memset(&info, 0, sizeof(info));
        info.present = true;
        info.lba48 = true;
        info.sectors = sectors;
        ahci_copy_model(ident, info.model, sizeof(info.model));
        if (!info.model[0]) memcpy(info.model, "SATA AHCI Disk", 15);

        if (ata_register_external_drive(&info, ahci_read_cb, ahci_write_cb, adev) >= 0)
            ahci_dev_count++;
    }
}

void ahci_init(void)
{
    ahci_dev_count = 0;
    pci_scan_class(0x01u, 0x06u, 0x01u, ahci_probe_controller);
}
