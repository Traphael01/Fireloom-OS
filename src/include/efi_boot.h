#pragma once

#include <stdbool.h>
#include <stdint.h>

void efi_boot_init_from_multiboot(void *multiboot_info);
bool efi_boot_runtime_available(void);
bool efi_boot_register_fireloom(uint32_t part_number, uint64_t start_lba,
                               uint64_t sector_count,
                               const uint8_t signature[16],
                               uint8_t mbr_type, uint8_t signature_type,
                               bool make_first);
