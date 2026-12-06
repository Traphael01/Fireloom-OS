#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Installa/sostituisce un file 8.3 sotto EFI/FIRELOOM su una FAT32 esistente.
// Non modifica MBR/GPT, la ESP, o file diversi da EFI/FIRELOOM/GRUBX64.EFI.
bool fat32_install_fireloom_efi(int drive, uint64_t partition_lba,
                                uint64_t partition_sectors,
                                const uint8_t *image, size_t image_size);
