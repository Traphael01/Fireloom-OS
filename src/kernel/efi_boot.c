#include "efi_boot.h"
#include "paging.h"
#include "string.h"
#include <stddef.h>

typedef uint64_t efi_status_t;
typedef struct { uint64_t signature; uint32_t revision, header_size, crc32, reserved; } efi_table_header_t;
typedef struct { uint32_t a; uint16_t b, c; uint8_t d[8]; } efi_guid_t;
typedef efi_status_t (__attribute__((ms_abi)) *efi_get_variable_t)(uint16_t *, efi_guid_t *, uint32_t *, size_t *, void *);
typedef efi_status_t (__attribute__((ms_abi)) *efi_set_variable_t)(uint16_t *, efi_guid_t *, uint32_t, size_t, void *);
typedef struct {
    efi_table_header_t hdr;
    void *get_time, *set_time, *get_wakeup_time, *set_wakeup_time;
    void *set_virtual_address_map, *convert_pointer;
    efi_get_variable_t get_variable;
    void *get_next_variable_name;
    efi_set_variable_t set_variable;
} efi_runtime_services_t;
typedef struct {
    efi_table_header_t hdr;
    uint16_t *firmware_vendor;
    uint32_t firmware_revision;
    uint32_t pad;
    void *console_in_handle, *console_in, *console_out_handle, *console_out;
    void *stderr_handle, *stderr;
    efi_runtime_services_t *runtime_services;
} efi_system_table_t;

static efi_system_table_t *efi_system_table;
static efi_runtime_services_t *efi_runtime;
static const efi_guid_t global_variable_guid = {
    0x8BE4DF61, 0x93CA, 0x11D2, {0xAA,0x0D,0x00,0xE0,0x98,0x03,0x2B,0x8C}
};

bool efi_boot_runtime_available(void)
{
    return efi_runtime && efi_runtime->get_variable && efi_runtime->set_variable;
}

void efi_boot_init_from_multiboot(void *mbi)
{
    efi_system_table = NULL;
    efi_runtime = NULL;
    if (!mbi) return;
    uint8_t *base = (uint8_t *)mbi;
    uint32_t total = *(uint32_t *)base;
    if (total < 16 || total > 65536) return;
    uint8_t *p = base + 8, *end = base + total;
    for (unsigned n = 0; n < 256 && p + 8 <= end; ++n)
    {
        uint32_t type = *(uint32_t *)p, size = *(uint32_t *)(p + 4);
        if (size < 8 || p + size > end) break;
        // Multiboot2 EFI64 system-table pointer tag (type 12).
        if (type == 12 && size >= 16)
        {
            uint64_t address = *(uint64_t *)(p + 8);
            if (address && address < 0x0000800000000000ull)
            {
                paging_map_range(address, sizeof(efi_system_table_t));
                efi_system_table_t *st = (efi_system_table_t *)(uintptr_t)address;
                if (st->hdr.signature == 0x5453595320494249ull &&
                    st->hdr.header_size >= sizeof(*st) && st->runtime_services)
                {
                    uint64_t rt_addr = (uint64_t)(uintptr_t)st->runtime_services;
                    paging_map_range(rt_addr, sizeof(efi_runtime_services_t));
                    if (st->runtime_services->hdr.signature == 0x56524553544E5552ull &&
                        st->runtime_services->hdr.header_size >= sizeof(efi_runtime_services_t))
                    {
                        efi_system_table = st;
                        efi_runtime = st->runtime_services;
                    }
                }
            }
            return;
        }
        if (type == 0) break;
        p += (size + 7u) & ~7u;
    }
}

static bool efi_status_ok(efi_status_t status) { return (status & (1ull << 63)) == 0; }
static uint64_t efi_error_code(efi_status_t status)
{
    return status & ~(1ull << 63);
}

static void ascii_to_utf16(uint16_t *out, const char *in)
{
    while (*in) *out++ = (uint8_t)*in++;
    *out = 0;
}

static void boot_var_name(uint16_t name[9], uint16_t number)
{
    static const char hex[] = "0123456789ABCDEF";
    name[0]='B'; name[1]='o'; name[2]='o'; name[3]='t';
    name[4]=hex[(number >> 12) & 15]; name[5]=hex[(number >> 8) & 15];
    name[6]=hex[(number >> 4) & 15]; name[7]=hex[number & 15]; name[8]=0;
}

bool efi_boot_register_fireloom(uint32_t part_number, uint64_t start_lba,
                                uint64_t sector_count,
                                const uint8_t signature[16],
                                uint8_t mbr_type, uint8_t signature_type,
                                bool make_first)
{
    if (!efi_runtime || !efi_runtime->get_variable || !efi_runtime->set_variable ||
        !signature || !part_number || !sector_count)
        return false;
    uint64_t get_addr = (uint64_t)(uintptr_t)efi_runtime->get_variable;
    uint64_t set_addr = (uint64_t)(uintptr_t)efi_runtime->set_variable;
    paging_map_range(get_addr, 4096);
    paging_map_range(set_addr, 4096);

    uint16_t name[9];
    uint16_t number = 0;
    bool found = false;
    for (uint32_t i = 0; i < 4096u; ++i)
    {
        boot_var_name(name, (uint16_t)i);
        size_t sz = 0;
        efi_status_t st = efi_runtime->get_variable(name,
            (efi_guid_t *)&global_variable_guid, NULL, &sz, NULL);
        if (!efi_status_ok(st))
        {
            uint64_t code = efi_error_code(st);
            if (code == 14) { number = (uint16_t)i; found = true; break; }
            if (code != 5) return false;
        }
    }
    if (!found) return false;

    // EFI_LOAD_OPTION + short-form HD() device path + EFI file path node.
    uint8_t option[256]; memset(option, 0, sizeof(option));
    size_t off = 0;
    uint32_t attributes = 1; // LOAD_OPTION_ACTIVE
    memcpy(option + off, &attributes, 4); off += 4;
    const char *path = "\\EFI\\FIRELOOM\\GRUBX64.EFI";
    size_t chars = 0; while (path[chars]) ++chars;
    uint16_t path_chars[40]; ascii_to_utf16(path_chars, path);
    uint16_t desc[16]; ascii_to_utf16(desc, "FireLoom");
    uint16_t desc_bytes = (uint16_t)(9 * 2);
    uint16_t file_path_len = (uint16_t)(4 + (chars + 1) * 2);
    uint16_t device_path_len = (uint16_t)(42 + file_path_len + 4);
    memcpy(option + off, &device_path_len, 2); off += 2;
    memcpy(option + off, desc, desc_bytes); off += desc_bytes;
    // Media Device Path / Hard Drive device path.
    option[off] = 4; option[off+1] = 1; option[off+2] = 42; option[off+3] = 0;
    memcpy(option + off + 4, &part_number, 4);
    memcpy(option + off + 8, &start_lba, 8);
    memcpy(option + off + 16, &sector_count, 8);
    memcpy(option + off + 24, signature, 16);
    option[off + 40] = mbr_type;
    option[off + 41] = signature_type;
    off += 42;
    option[off] = 4; option[off+1] = 4;
    memcpy(option + off + 2, &file_path_len, 2);
    memcpy(option + off + 4, path_chars, (chars + 1) * 2);
    off += file_path_len;
    option[off] = 0x7F; option[off+1] = 0xFF; option[off+2] = 4; option[off+3] = 0;
    off += 4;

    boot_var_name(name, number);
    if (!efi_status_ok(efi_runtime->set_variable(name,
            (efi_guid_t *)&global_variable_guid, 7, off, option)))
        return false;

    uint16_t order_name[10]; ascii_to_utf16(order_name, "BootOrder");
    uint16_t order[128]; size_t order_bytes = sizeof(order);
    uint32_t attrs = 0;
    efi_status_t get_order = efi_runtime->get_variable(order_name,
        (efi_guid_t *)&global_variable_guid, &attrs, &order_bytes, order);
    size_t count = 0;
    if (efi_status_ok(get_order))
    {
        if (order_bytes % 2 || order_bytes > sizeof(order)) return false;
        count = order_bytes / 2;
    }
    else if (efi_error_code(get_order) == 5) return false; // Non sovrascrivere un BootOrder troppo grande.
    else if (efi_error_code(get_order) != 14) return false;
    bool already = false;
    for (size_t i = 0; i < count; ++i) if (order[i] == number) already = true;
    if (!already)
    {
        if (count >= 128) return false;
        if (make_first)
        {
            for (size_t i = count; i > 0; --i) order[i] = order[i - 1];
            order[0] = number;
        }
        else order[count] = number;
        ++count;
    }
    else if (make_first)
    {
        size_t at = 0;
        while (at < count && order[at] != number) ++at;
        for (size_t i = at; i > 0; --i) order[i] = order[i - 1];
        order[0] = number;
    }
    return efi_status_ok(efi_runtime->set_variable(order_name,
        (efi_guid_t *)&global_variable_guid, 7, count * 2, order));
}
