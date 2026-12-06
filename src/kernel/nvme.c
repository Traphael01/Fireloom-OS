// Fire Loom NVMe PCIe Driver
#include "nvme.h"
#include "ata.h"
#include "io.h"
#include "malloc.h"
#include "paging.h"
#include "pci_scan.h"
#include "string.h"
#include <stdint.h>
#include <stddef.h>

#define NVME_MAX_CTRLS   4
#define NVME_MAX_NS      16
#define NVME_Q_DEPTH     64u
#define NVME_DMA_PAGES   16u
#define NVME_DMA_BYTES   (NVME_DMA_PAGES * 4096u)

#define NVME_REG_CAP     0x00u
#define NVME_REG_CC      0x14u
#define NVME_REG_CSTS    0x1Cu
#define NVME_REG_AQA     0x24u
#define NVME_REG_ASQ     0x28u
#define NVME_REG_ACQ     0x30u

typedef struct __attribute__((packed)) {
    uint32_t cdw0;
    uint32_t nsid;
    uint64_t rsv2;
    uint64_t mptr;
    uint64_t prp1;
    uint64_t prp2;
    uint32_t cdw10;
    uint32_t cdw11;
    uint32_t cdw12;
    uint32_t cdw13;
    uint32_t cdw14;
    uint32_t cdw15;
} nvme_sqe_t;

typedef struct __attribute__((packed)) {
    uint32_t result;
    uint32_t rsv;
    uint16_t sq_head;
    uint16_t sq_id;
    uint16_t cid;
    uint16_t status;
} nvme_cqe_t;

typedef struct {
    volatile uint8_t *mmio;
    uint32_t dstrd;
    nvme_sqe_t *admin_sq;
    volatile nvme_cqe_t *admin_cq;
    uint16_t admin_sq_tail;
    uint16_t admin_cq_head;
    uint8_t admin_cq_phase;
    nvme_sqe_t *io_sq;
    volatile nvme_cqe_t *io_cq;
    uint16_t io_sq_tail;
    uint16_t io_cq_head;
    uint8_t io_cq_phase;
    uint16_t next_cid;
    uint8_t *dma_buf;
    uint64_t *prp_list;
    char model[41];
} nvme_ctrl_t;

typedef struct {
    nvme_ctrl_t *ctrl;
    uint32_t nsid;
    uint32_t lba_bytes;
    uint64_t nsze_lba;
} nvme_ns_t;

static nvme_ctrl_t nvme_ctrls[NVME_MAX_CTRLS];
static int nvme_ctrl_count = 0;
static nvme_ns_t nvme_namespaces[NVME_MAX_NS];
static int nvme_ns_count = 0;

static inline uint32_t nvme_rd32(volatile uint8_t *base, uint32_t off)
{
    return *(const volatile uint32_t *)(base + off);
}

static inline uint64_t nvme_rd64(volatile uint8_t *base, uint32_t off)
{
    uint64_t lo = *(const volatile uint32_t *)(base + off);
    uint64_t hi = *(const volatile uint32_t *)(base + off + 4u);
    return lo | (hi << 32);
}

static inline void nvme_wr32(volatile uint8_t *base, uint32_t off, uint32_t val)
{
    *(volatile uint32_t *)(base + off) = val;
}

static inline void nvme_wr64(volatile uint8_t *base, uint32_t off, uint64_t val)
{
    *(volatile uint32_t *)(base + off) = (uint32_t)val;
    *(volatile uint32_t *)(base + off + 4u) = (uint32_t)(val >> 32);
}

static void *nvme_alloc_4k(size_t size)
{
    uintptr_t raw = (uintptr_t)malloc(size + 4096u);
    if (!raw) return NULL;
    uintptr_t aligned = (raw + 4095u) & ~(uintptr_t)4095u;
    memset((void *)aligned, 0, size);
    return (void *)aligned;
}

static void nvme_ring_sq(nvme_ctrl_t *c, uint16_t qid, uint16_t tail)
{
    uint32_t off = 0x1000u + (uint32_t)(2u * qid) * c->dstrd;
    nvme_wr32(c->mmio, off, tail);
}

static void nvme_ring_cq(nvme_ctrl_t *c, uint16_t qid, uint16_t head)
{
    uint32_t off = 0x1000u + (uint32_t)(2u * qid + 1u) * c->dstrd;
    nvme_wr32(c->mmio, off, head);
}

static bool nvme_exec(nvme_ctrl_t *c, bool is_io, const nvme_sqe_t *cmd_in)
{
    nvme_sqe_t *sq = is_io ? c->io_sq : c->admin_sq;
    volatile nvme_cqe_t *cq = is_io ? c->io_cq : c->admin_cq;
    uint16_t *sq_tail = is_io ? &c->io_sq_tail : &c->admin_sq_tail;
    uint16_t *cq_head = is_io ? &c->io_cq_head : &c->admin_cq_head;
    uint8_t *cq_phase = is_io ? &c->io_cq_phase : &c->admin_cq_phase;
    uint16_t qid = is_io ? 1u : 0u;

    uint16_t cid = ++c->next_cid;
    if (cid == 0) cid = ++c->next_cid;

    nvme_sqe_t cmd = *cmd_in;
    cmd.cdw0 = (cmd.cdw0 & 0x0000FFFFu) | ((uint32_t)cid << 16);
    sq[*sq_tail] = cmd;
    *sq_tail = (uint16_t)((*sq_tail + 1u) % NVME_Q_DEPTH);
    __asm__ volatile("sfence" ::: "memory");
    nvme_ring_sq(c, qid, *sq_tail);

    bool ok = false;
    for (uint32_t i = 0; i < 30000000u; ++i) {
        uint16_t st = cq[*cq_head].status;
        if ((st & 1u) == *cq_phase) {
            uint16_t code = (st >> 1) & 0x7FFu;
            ok = (code == 0);
            *cq_head = (uint16_t)((*cq_head + 1u) % NVME_Q_DEPTH);
            if (*cq_head == 0) *cq_phase ^= 1u;
            nvme_ring_cq(c, qid, *cq_head);
            return ok;
        }
        __asm__ volatile("pause");
    }
    return false;
}

static void nvme_setup_prp(nvme_ctrl_t *c, nvme_sqe_t *cmd, uint32_t bytes)
{
    uint64_t base = (uint64_t)(uintptr_t)c->dma_buf;
    cmd->prp1 = base;
    uint32_t pages = (bytes + 4095u) / 4096u;
    if (pages <= 1u) {
        cmd->prp2 = 0;
    } else if (pages == 2u) {
        cmd->prp2 = base + 4096u;
    } else {
        for (uint32_t i = 1; i < pages && i < 512u; ++i)
            c->prp_list[i - 1] = base + (uint64_t)i * 4096u;
        cmd->prp2 = (uint64_t)(uintptr_t)c->prp_list;
    }
}

static bool nvme_io_blocks(nvme_ns_t *ns, uint64_t lba_native, uint16_t nlba, bool write)
{
    uint32_t bytes = (uint32_t)nlba * ns->lba_bytes;
    if (!nlba || bytes > NVME_DMA_BYTES) return false;
    nvme_sqe_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0 = write ? 0x01u : 0x02u; // NVM Write / Read
    cmd.nsid = ns->nsid;
    nvme_setup_prp(ns->ctrl, &cmd, bytes);
    cmd.cdw10 = (uint32_t)lba_native;
    cmd.cdw11 = (uint32_t)(lba_native >> 32);
    cmd.cdw12 = (uint32_t)(nlba - 1u);
    return nvme_exec(ns->ctrl, true, &cmd);
}

static bool nvme_read_cb(void *ctx, uint64_t lba, uint8_t count, uint8_t *buffer)
{
    nvme_ns_t *ns = (nvme_ns_t *)ctx;
    if (!ns || !buffer || count == 0) return false;

    if (ns->lba_bytes == 512u) {
        uint32_t rem = count;
        uint64_t cur = lba;
        uint8_t *dst = buffer;
        uint16_t max_chunk = (uint16_t)(NVME_DMA_BYTES / 512u);
        while (rem > 0) {
            uint16_t chunk = (rem > max_chunk) ? max_chunk : (uint16_t)rem;
            if (!nvme_io_blocks(ns, cur, chunk, false)) return false;
            memcpy(dst, ns->ctrl->dma_buf, (size_t)chunk * 512u);
            cur += chunk;
            dst += (size_t)chunk * 512u;
            rem -= chunk;
        }
        return true;
    }

    if (ns->lba_bytes == 4096u) {
        for (uint32_t i = 0; i < count; ++i) {
            uint64_t cur_512 = lba + i;
            uint64_t blk = cur_512 / 8u;
            uint32_t sub = (uint32_t)(cur_512 % 8u);
            if (!nvme_io_blocks(ns, blk, 1u, false)) return false;
            memcpy(buffer + (size_t)i * 512u, ns->ctrl->dma_buf + (size_t)sub * 512u, 512u);
        }
        return true;
    }
    return false;
}

static bool nvme_write_cb(void *ctx, uint64_t lba, uint8_t count, uint8_t *buffer)
{
    nvme_ns_t *ns = (nvme_ns_t *)ctx;
    if (!ns || !buffer || count == 0) return false;

    if (ns->lba_bytes == 512u) {
        uint32_t rem = count;
        uint64_t cur = lba;
        const uint8_t *src = buffer;
        uint16_t max_chunk = (uint16_t)(NVME_DMA_BYTES / 512u);
        while (rem > 0) {
            uint16_t chunk = (rem > max_chunk) ? max_chunk : (uint16_t)rem;
            memcpy(ns->ctrl->dma_buf, src, (size_t)chunk * 512u);
            if (!nvme_io_blocks(ns, cur, chunk, true)) return false;
            cur += chunk;
            src += (size_t)chunk * 512u;
            rem -= chunk;
        }
        return true;
    }

    if (ns->lba_bytes == 4096u) {
        for (uint32_t i = 0; i < count; ++i) {
            uint64_t cur_512 = lba + i;
            uint64_t blk = cur_512 / 8u;
            uint32_t sub = (uint32_t)(cur_512 % 8u);
            if (!nvme_io_blocks(ns, blk, 1u, false)) return false;
            memcpy(ns->ctrl->dma_buf + (size_t)sub * 512u, buffer + (size_t)i * 512u, 512u);
            if (!nvme_io_blocks(ns, blk, 1u, true)) return false;
        }
        return true;
    }
    return false;
}

static void nvme_probe_controller(const pci_dev_t *pdev)
{
    if (nvme_ctrl_count >= NVME_MAX_CTRLS) return;

    uint32_t cmd_reg = pci_dev_rd32(pdev, 0x04);
    cmd_reg |= (1u << 1) | (1u << 2) | (1u << 10); // MEM + BusMaster + INTx disable
    pci_dev_wr32(pdev, 0x04, cmd_reg);

    uint32_t bar0 = pci_dev_rd32(pdev, 0x10);
    if (!bar0 || bar0 == 0xFFFFFFFFu || (bar0 & 1u)) return;
    uint64_t mmio_phys = (uint64_t)(bar0 & ~0xFu);
    if (((bar0 >> 1) & 3u) == 2u)
        mmio_phys |= (uint64_t)pci_dev_rd32(pdev, 0x14) << 32;
    if (!mmio_phys) return;

    paging_map_range(mmio_phys, 0x10000u);
    volatile uint8_t *mmio = (volatile uint8_t *)(uintptr_t)mmio_phys;

    uint64_t cap = nvme_rd64(mmio, NVME_REG_CAP);
    uint32_t dstrd = 4u << (uint32_t)((cap >> 32) & 0x0Fu);
    uint32_t mpsmin = (uint32_t)((cap >> 48) & 0x0Fu);

    // Disabilita controller prima di riconfigurare le Admin Queue
    uint32_t cc = nvme_rd32(mmio, NVME_REG_CC);
    if (cc & 1u) {
        nvme_wr32(mmio, NVME_REG_CC, cc & ~1u);
        for (uint32_t i = 0; i < 20000000u; ++i) {
            if (!(nvme_rd32(mmio, NVME_REG_CSTS) & 1u)) break;
            if (i + 1 == 20000000u) return;
            __asm__ volatile("pause");
        }
    }

    nvme_ctrl_t *ctrl = &nvme_ctrls[nvme_ctrl_count];
    memset(ctrl, 0, sizeof(*ctrl));
    ctrl->mmio = mmio;
    ctrl->dstrd = dstrd;
    ctrl->admin_cq_phase = 1;
    ctrl->io_cq_phase = 1;
    ctrl->admin_sq = (nvme_sqe_t *)nvme_alloc_4k(NVME_Q_DEPTH * sizeof(nvme_sqe_t));
    ctrl->admin_cq = (volatile nvme_cqe_t *)nvme_alloc_4k(NVME_Q_DEPTH * sizeof(nvme_cqe_t));
    ctrl->io_sq = (nvme_sqe_t *)nvme_alloc_4k(NVME_Q_DEPTH * sizeof(nvme_sqe_t));
    ctrl->io_cq = (volatile nvme_cqe_t *)nvme_alloc_4k(NVME_Q_DEPTH * sizeof(nvme_cqe_t));
    ctrl->dma_buf = (uint8_t *)nvme_alloc_4k(NVME_DMA_BYTES);
    ctrl->prp_list = (uint64_t *)nvme_alloc_4k(4096u);
    if (!ctrl->admin_sq || !ctrl->admin_cq || !ctrl->io_sq ||
        !ctrl->io_cq || !ctrl->dma_buf || !ctrl->prp_list)
        return;

    nvme_wr32(mmio, NVME_REG_AQA, ((NVME_Q_DEPTH - 1u) << 16) | (NVME_Q_DEPTH - 1u));
    nvme_wr64(mmio, NVME_REG_ASQ, (uint64_t)(uintptr_t)ctrl->admin_sq);
    nvme_wr64(mmio, NVME_REG_ACQ, (uint64_t)(uintptr_t)ctrl->admin_cq);

    // IOCQES=4 (16B), IOSQES=6 (64B), MPS=mpsmin, CSS=0 (NVM), EN=1
    nvme_wr32(mmio, NVME_REG_CC, (4u << 20) | (6u << 16) | (mpsmin << 7) | 1u);
    for (uint32_t i = 0; i < 20000000u; ++i) {
        uint32_t csts = nvme_rd32(mmio, NVME_REG_CSTS);
        if (csts & 2u) return; // CFS fatal
        if (csts & 1u) break;
        if (i + 1 == 20000000u) return;
        __asm__ volatile("pause");
    }

    // Identify Controller (CNS=1)
    nvme_sqe_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0 = 0x06u;
    cmd.prp1 = (uint64_t)(uintptr_t)ctrl->dma_buf;
    cmd.cdw10 = 1u;
    if (!nvme_exec(ctrl, false, &cmd)) return;

    uint32_t nn = 0;
    memcpy(&nn, ctrl->dma_buf + 516, 4);
    if (nn == 0) return;
    if (nn > 8u) nn = 8u;

    memcpy(ctrl->model, ctrl->dma_buf + 24, 40);
    ctrl->model[40] = '\0';
    int mlen = 40;
    while (mlen > 0 && (ctrl->model[mlen - 1] == ' ' || ctrl->model[mlen - 1] == '\0'))
        ctrl->model[--mlen] = '\0';
    if (!ctrl->model[0]) memcpy(ctrl->model, "NVMe SSD", 9);

    // Create I/O CQ (QID=1)
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0 = 0x05u;
    cmd.prp1 = (uint64_t)(uintptr_t)ctrl->io_cq;
    cmd.cdw10 = ((NVME_Q_DEPTH - 1u) << 16) | 1u;
    cmd.cdw11 = 1u; // Physically Contiguous
    if (!nvme_exec(ctrl, false, &cmd)) return;

    // Create I/O SQ (QID=1 -> CQID=1)
    memset(&cmd, 0, sizeof(cmd));
    cmd.cdw0 = 0x01u;
    cmd.prp1 = (uint64_t)(uintptr_t)ctrl->io_sq;
    cmd.cdw10 = ((NVME_Q_DEPTH - 1u) << 16) | 1u;
    cmd.cdw11 = (1u << 16) | 1u; // CQID=1, PC=1
    if (!nvme_exec(ctrl, false, &cmd)) return;

    nvme_ctrl_count++;

    for (uint32_t nsid = 1; nsid <= nn && nvme_ns_count < NVME_MAX_NS; ++nsid) {
        memset(&cmd, 0, sizeof(cmd));
        cmd.cdw0 = 0x06u;
        cmd.nsid = nsid;
        cmd.prp1 = (uint64_t)(uintptr_t)ctrl->dma_buf;
        cmd.cdw10 = 0u; // Identify Namespace
        if (!nvme_exec(ctrl, false, &cmd)) continue;

        uint64_t nsze = 0;
        memcpy(&nsze, ctrl->dma_buf, 8);
        if (!nsze) continue;

        uint8_t flbas = ctrl->dma_buf[26] & 0x0Fu;
        uint8_t lbads = ctrl->dma_buf[128u + flbas * 4u + 2u];
        uint32_t lba_bytes = (lbads >= 9u && lbads <= 12u) ? (1u << lbads) : 512u;
        if (lba_bytes != 512u && lba_bytes != 4096u) continue;

        nvme_ns_t *ns = &nvme_namespaces[nvme_ns_count];
        ns->ctrl = ctrl;
        ns->nsid = nsid;
        ns->lba_bytes = lba_bytes;
        ns->nsze_lba = nsze;

        ata_drive_t info;
        memset(&info, 0, sizeof(info));
        info.present = true;
        info.lba48 = true;
        info.sectors = nsze * (uint64_t)(lba_bytes / 512u);
        memcpy(info.model, ctrl->model, sizeof(info.model));

        if (ata_register_external_drive(&info, nvme_read_cb, nvme_write_cb, ns) >= 0)
            nvme_ns_count++;
    }
}

void nvme_init(void)
{
    nvme_ctrl_count = 0;
    nvme_ns_count = 0;
    pci_scan_class(0x01u, 0x08u, 0x02u, nvme_probe_controller);
}
