// Fire Loom Power Management Implementation
#include "power.h"
#include "io.h"
#include "paging.h"
#include "string.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct __attribute__((packed)) {
    char signature[8];
    uint8_t checksum;
    char oem_id[6];
    uint8_t revision;
    uint32_t rsdt_addr;
    uint32_t length;
    uint64_t xsdt_addr;
    uint8_t ext_checksum;
    uint8_t reserved[3];
} acpi_rsdp_t;

typedef struct __attribute__((packed)) {
    char signature[4];
    uint32_t length;
    uint8_t revision;
    uint8_t checksum;
    char oem_id[6];
    char oem_table_id[8];
    uint32_t oem_revision;
    uint32_t creator_id;
    uint32_t creator_revision;
} acpi_sdt_hdr_t;

static bool acpi_checksum_ok(const void *ptr, size_t len)
{
    const uint8_t *b = (const uint8_t *)ptr;
    uint8_t sum = 0;
    for (size_t i = 0; i < len; ++i) sum += b[i];
    return sum == 0;
}

static const acpi_rsdp_t *acpi_find_rsdp_in_range(uint64_t start, uint64_t end)
{
    paging_map_range(start, end - start);
    for (uint64_t addr = start; addr + 20 <= end; addr += 16) {
        const acpi_rsdp_t *r = (const acpi_rsdp_t *)(uintptr_t)addr;
        if (memcmp(r->signature, "RSD PTR ", 8) != 0) continue;
        if (!acpi_checksum_ok(r, 20)) continue;
        if (r->revision >= 2) {
            if (addr + sizeof(acpi_rsdp_t) > end) continue;
            if (!acpi_checksum_ok(r, sizeof(acpi_rsdp_t))) continue;
        }
        return r;
    }
    return NULL;
}

static acpi_rsdp_t multiboot_rsdp;
static bool multiboot_rsdp_valid = false;

void power_init_from_multiboot(const void *multiboot_info)
{
    if (!multiboot_info) return;
    uint32_t total = *(const uint32_t *)multiboot_info;
    if (total < 16 || total > 0x100000u) return;
    const uint8_t *ptr = (const uint8_t *)multiboot_info + 8;
    const uint8_t *end = (const uint8_t *)multiboot_info + total;
    while (ptr + 8 <= end) {
        uint32_t type = *(const uint32_t *)ptr;
        uint32_t size = *(const uint32_t *)(ptr + 4);
        if (type == 0 || size < 8) break;
        if ((type == 15 || type == 14) && size >= 8 + 20) {
            size_t copy_len = size - 8;
            if (copy_len > sizeof(acpi_rsdp_t)) copy_len = sizeof(acpi_rsdp_t);
            memcpy(&multiboot_rsdp, ptr + 8, copy_len);
            if (memcmp(multiboot_rsdp.signature, "RSD PTR ", 8) == 0) {
                multiboot_rsdp_valid = true;
                if (type == 15) return; // preferisci ACPI 2.0+
            }
        }
        ptr += (size + 7u) & ~7u;
    }
}

static const acpi_rsdp_t *acpi_find_rsdp(void)
{
    if (multiboot_rsdp_valid) return &multiboot_rsdp;
    paging_map_range(0, 0x1000);
    uint64_t ebda = (uint64_t)(*(const volatile uint16_t *)(uintptr_t)0x40E) << 4;
    if (ebda >= 0x80000 && ebda < 0xA0000) {
        const acpi_rsdp_t *r = acpi_find_rsdp_in_range(ebda, ebda + 1024);
        if (r) return r;
    }
    return acpi_find_rsdp_in_range(0x000E0000ULL, 0x00100000ULL);
}

static const acpi_sdt_hdr_t *acpi_map_sdt(uint64_t phys)
{
    if (!phys) return NULL;
    paging_map_range(phys, sizeof(acpi_sdt_hdr_t));
    const acpi_sdt_hdr_t *hdr = (const acpi_sdt_hdr_t *)(uintptr_t)phys;
    if (hdr->length < sizeof(acpi_sdt_hdr_t) || hdr->length > 0x100000u) return NULL;
    paging_map_range(phys, hdr->length);
    if (!acpi_checksum_ok(hdr, hdr->length)) return NULL;
    return hdr;
}

static const acpi_sdt_hdr_t *acpi_find_table_nth(const acpi_rsdp_t *rsdp,
                                               const char sig[4], size_t index)
{
    size_t match = 0;
    if (rsdp->revision >= 2 && rsdp->xsdt_addr) {
        const acpi_sdt_hdr_t *xsdt = acpi_map_sdt(rsdp->xsdt_addr);
        if (xsdt) {
            size_t count = (xsdt->length - sizeof(acpi_sdt_hdr_t)) / 8;
            const uint64_t *entries = (const uint64_t *)((const uint8_t *)xsdt + sizeof(acpi_sdt_hdr_t));
            for (size_t i = 0; i < count; ++i) {
                const acpi_sdt_hdr_t *t = acpi_map_sdt(entries[i]);
                if (t && memcmp(t->signature, sig, 4) == 0) {
                    if (match++ == index) return t;
                }
            }
            return NULL;
        }
    }
    if (rsdp->rsdt_addr) {
        const acpi_sdt_hdr_t *rsdt = acpi_map_sdt(rsdp->rsdt_addr);
        if (rsdt) {
            size_t count = (rsdt->length - sizeof(acpi_sdt_hdr_t)) / 4;
            const uint32_t *entries = (const uint32_t *)((const uint8_t *)rsdt + sizeof(acpi_sdt_hdr_t));
            for (size_t i = 0; i < count; ++i) {
                const acpi_sdt_hdr_t *t = acpi_map_sdt(entries[i]);
                if (t && memcmp(t->signature, sig, 4) == 0) {
                    if (match++ == index) return t;
                }
            }
        }
    }
    return NULL;
}

static const acpi_sdt_hdr_t *acpi_find_table(const acpi_rsdp_t *rsdp, const char sig[4])
{
    return acpi_find_table_nth(rsdp, sig, 0);
}

static bool aml_parse_byte(const uint8_t *p, size_t rem, uint8_t *out, size_t *adv)
{
    if (rem == 0) return false;
    if (p[0] == 0x00) { *out = 0; *adv = 1; return true; }
    if (p[0] == 0x01) { *out = 1; *adv = 1; return true; }
    if (p[0] == 0x0A && rem >= 2) { *out = p[1]; *adv = 2; return true; }
    if (p[0] == 0x0B && rem >= 3) { *out = p[1]; *adv = 3; return true; }
    if (p[0] == 0x0C && rem >= 5) { *out = p[1]; *adv = 5; return true; }
    return false;
}

static bool acpi_parse_s5(const acpi_sdt_hdr_t *tbl, uint8_t *slp_typa, uint8_t *slp_typb)
{
    if (!tbl || tbl->length <= sizeof(acpi_sdt_hdr_t)) return false;
    const uint8_t *b = (const uint8_t *)tbl + sizeof(acpi_sdt_hdr_t);
    size_t len = tbl->length - sizeof(acpi_sdt_hdr_t);
    for (size_t i = 0; i + 8 < len; ++i) {
        if (memcmp(b + i, "_S5_", 4) != 0) continue;
        // Verifica che prima ci sia NameOp (0x08) o backslash ('\\') o root prefix,
        // oppure che subito dopo ci sia PackageOp (0x12).
        size_t pos = i + 4;
        if (b[pos] != 0x12) continue; // PackageOp
        pos++;
        uint8_t pkg_lead = b[pos++];
        size_t pkg_extra = (pkg_lead >> 6) & 3u;
        if (pos + pkg_extra + 2 >= len) continue;
        pos += pkg_extra;
        pos++; // NumElements
        size_t adv = 0;
        if (!aml_parse_byte(b + pos, len - pos, slp_typa, &adv)) continue;
        pos += adv;
        if (!aml_parse_byte(b + pos, len - pos, slp_typb, &adv)) *slp_typb = *slp_typa;
        return true;
    }
    return false;
}

typedef struct __attribute__((packed)) {
    uint8_t space_id;    // 0 = Memory, 1 = System I/O
    uint8_t bit_width;
    uint8_t bit_offset;
    uint8_t access_size;
    uint64_t address;
} acpi_gas_t;

static uint16_t acpi_gas_read16(const acpi_gas_t *g)
{
    if (!g->address) return 0;
    if (g->space_id == 1) return inw((uint16_t)g->address);
    if (g->space_id == 0) {
        paging_map_range(g->address, 4);
        return *(const volatile uint16_t *)(uintptr_t)g->address;
    }
    return 0;
}

static void acpi_gas_write16(const acpi_gas_t *g, uint16_t v)
{
    if (!g->address) return;
    if (g->space_id == 1) {
        outw((uint16_t)g->address, v);
    } else if (g->space_id == 0) {
        paging_map_range(g->address, 4);
        *(volatile uint16_t *)(uintptr_t)g->address = v;
    }
}

static void acpi_gas_write8(const acpi_gas_t *g, uint8_t v)
{
    if (!g->address) return;
    if (g->space_id == 1) {
        outb((uint16_t)g->address, v);
    } else if (g->space_id == 0) {
        paging_map_range(g->address, 4);
        *(volatile uint8_t *)(uintptr_t)g->address = v;
    }
}

static void acpi_try_shutdown(void)
{
    const acpi_rsdp_t *rsdp = acpi_find_rsdp();
    if (!rsdp) return;
    const acpi_sdt_hdr_t *fadt = acpi_find_table(rsdp, "FACP");
    if (!fadt || fadt->length < 72) return;

    const uint8_t *f = (const uint8_t *)fadt;
    uint32_t smi_cmd = *(const uint32_t *)(f + 48);
    uint8_t acpi_enable = *(const uint8_t *)(f + 52);
    uint32_t pm1a_evt = *(const uint32_t *)(f + 56);
    uint32_t pm1b_evt = *(const uint32_t *)(f + 60);
    uint32_t pm1a_cnt32 = *(const uint32_t *)(f + 64);
    uint32_t pm1b_cnt32 = *(const uint32_t *)(f + 68);
    uint32_t fadt_flags = (fadt->length >= 116) ? *(const uint32_t *)(f + 112) : 0;

    acpi_gas_t pm1a_cnt = { 1, 16, 0, 2, pm1a_cnt32 };
    acpi_gas_t pm1b_cnt = { 1, 16, 0, 2, pm1b_cnt32 };
    if (fadt->length >= 184) {
        const acpi_gas_t *xa = (const acpi_gas_t *)(f + 172);
        if (xa->address && (xa->space_id == 0 || xa->space_id == 1))
            pm1a_cnt = *xa;
    }
    if (fadt->length >= 196) {
        const acpi_gas_t *xb = (const acpi_gas_t *)(f + 184);
        if (xb->address && (xb->space_id == 0 || xb->space_id == 1))
            pm1b_cnt = *xb;
    }

    uint64_t dsdt_phys = *(const uint32_t *)(f + 40);
    if (fadt->length >= 148) {
        uint64_t x_dsdt = *(const uint64_t *)(f + 140);
        if (x_dsdt) dsdt_phys = x_dsdt;
    }

    uint8_t slp_typa = 0, slp_typb = 0;
    bool found_s5 = false;
    if (dsdt_phys) {
        const acpi_sdt_hdr_t *dsdt = acpi_map_sdt(dsdt_phys);
        if (dsdt && acpi_parse_s5(dsdt, &slp_typa, &slp_typb))
            found_s5 = true;
    }
    for (size_t idx = 0; !found_s5 && idx < 16; ++idx) {
        const acpi_sdt_hdr_t *ssdt = acpi_find_table_nth(rsdp, "SSDT", idx);
        if (!ssdt) break;
        if (acpi_parse_s5(ssdt, &slp_typa, &slp_typb))
            found_s5 = true;
    }
    if (!found_s5) {
        // Fallback comune sui chipset Intel/PC se _S5_ non fosse esposto in forma standard
        slp_typa = 5;
        slp_typb = 5;
    }

    // Hardware-reduced ACPI (Modern Standby / alcuni portatili recenti)
    if ((fadt_flags & (1u << 20)) && fadt->length >= 256) {
        const acpi_gas_t *sleep_ctrl = (const acpi_gas_t *)(f + 244);
        if (sleep_ctrl->address && (sleep_ctrl->space_id == 0 || sleep_ctrl->space_id == 1)) {
            uint8_t val = (uint8_t)(((slp_typa & 7u) << 2) | (1u << 5));
            acpi_gas_write8(sleep_ctrl, val);
            for (volatile unsigned int i = 0; i < 5000000; ++i)
                __asm__ volatile("pause");
        }
    }

    if (!pm1a_cnt.address) return;

    if (smi_cmd && acpi_enable && !(acpi_gas_read16(&pm1a_cnt) & 1u)) {
        outb((uint16_t)smi_cmd, acpi_enable);
        for (volatile unsigned int i = 0; i < 200000; ++i) {
            if (acpi_gas_read16(&pm1a_cnt) & 1u) break;
            __asm__ volatile("pause");
        }
    }

    // Pulisci WAK_STS (bit 15) su PM1_STS prima di entrare in S5
    if (pm1a_evt) outw((uint16_t)pm1a_evt, (uint16_t)(1u << 15));
    if (pm1b_evt) outw((uint16_t)pm1b_evt, (uint16_t)(1u << 15));

    uint16_t cur_a = acpi_gas_read16(&pm1a_cnt);
    uint16_t val_a = (uint16_t)((cur_a & ~0x3C00u) | (((uint16_t)slp_typa & 7u) << 10) | (1u << 13));
    acpi_gas_write16(&pm1a_cnt, val_a);
    if (pm1b_cnt.address) {
        uint16_t cur_b = acpi_gas_read16(&pm1b_cnt);
        uint16_t val_b = (uint16_t)((cur_b & ~0x3C00u) | (((uint16_t)slp_typb & 7u) << 10) | (1u << 13));
        acpi_gas_write16(&pm1b_cnt, val_b);
    }

    for (volatile unsigned int i = 0; i < 5000000; ++i)
        __asm__ volatile("pause");
}

static void force_triple_fault(void)
{
    // IDT vuota: INT genera #GP, poi #DF non consegnabile e reset CPU.
    struct __attribute__((packed)) {
        uint16_t limit;
        uint64_t base;
    } empty_idt = { 0, 0 };
    __asm__ volatile("lidt %0\n\tint $0" : : "m"(empty_idt) : "memory");
}

// Riavvio con timeout: alcuni portatili non espongono un controller i8042.
void system_reboot(void)
{
    __asm__ volatile("cli");

    // PCI reset control: prima richiesta, poi reset di sistema.
    outb(0xCF9, 0x02);
    for (volatile unsigned int i = 0; i < 100000; ++i)
        __asm__ volatile("pause");
    outb(0xCF9, 0x06);

    // i8042, se presente. Limita ogni attesa: 0xFF indica spesso assenza.
    for (unsigned int n = 0; n < 100000; ++n) {
        uint8_t status = inb(0x64);
        if (status == 0xFF) break;
        if (status & 1u) { (void)inb(0x60); continue; }
        if (!(status & 2u)) {
            outb(0x64, 0xFE);
            for (volatile unsigned int i = 0; i < 100000; ++i)
                __asm__ volatile("pause");
            break;
        }
    }

    force_triple_fault();
    for (;;) __asm__ volatile("cli; hlt");
}

// Shutdown via ACPI (or halt if not available)
void system_shutdown(void)
{
    // Disable interrupts
    __asm__ volatile("cli");

    // Real hardware ACPI S5 shutdown
    acpi_try_shutdown();

    // ACPI shutdown (works in QEMU and many systems)
    // Port 0x604 with value 0x2000 (QEMU specific)
    outw(0x604, 0x2000);

    // Bochs/old QEMU
    outw(0xB004, 0x2000);

    // VirtualBox
    outw(0x4004, 0x3400);

    // If ACPI fails, just halt
    system_halt();
}

// Halt CPU (low power mode)
void system_halt(void)
{
    __asm__ volatile("cli"); // Disable interrupts

    while (1)
    {
        __asm__ volatile("hlt"); // Halt until interrupt (saves power)
    }
}
