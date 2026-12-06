// Fire Loom disk toolkit: probe, formattazione exFAT, albero installer.
// Usato dall'installer (wizard tkloom) e dal comando shell "disk".
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum
{
    DISK_EMPTY = 0,   // tutti zeri
    DISK_EXFAT = 1,   // boot sector exFAT a LBA0
    DISK_MBR   = 2,   // firma 0xAA55, partizioni
    DISK_UNKNOWN = 3, // altro / illeggibile
} disk_kind_t;

typedef struct
{
    bool present;
    bool is_cdrom;
    uint64_t sectors;   // settori da 512B
    char model[41];     // da IDENTIFY
    disk_kind_t kind;   // cosa c'e' sopra
    char label[32];     // label exFAT (o "")
    uint64_t part_start;   // (MBR) prima partizione: LBA inizio
    uint64_t part_sectors; // (MBR) prima partizione: settori
} disk_probe_t;

#define DISK_MAX_PARTITIONS 128
typedef enum
{
    DISK_FS_UNKNOWN = 0,
    DISK_FS_EXFAT,
    DISK_FS_FAT32,
    DISK_FS_NTFS,
    DISK_FS_EXT4,
} disk_fs_t;

typedef struct
{
    uint32_t number;       // Numero 1-based nella tabella
    uint64_t first_sector;
    uint64_t sector_count;
    uint8_t mbr_type;      // 0 se GPT
    bool gpt;
    bool logical;          // partizione logica dentro un'estesa MBR
    disk_fs_t filesystem;  // Identificazione per firme, non prova di integrita'
} disk_partition_t;

// Riconoscimento disco (sola lettura). False se indice non valido/assente.
bool disk_probe(int index, disk_probe_t *out);
const char *disk_fs_str(disk_fs_t fs);
int disk_partition_count(int index);
bool disk_partition_info(int index, int number, disk_partition_t *out);
uint32_t disk_largest_free_mib(int index);
bool disk_create_partition_mbr(int index, uint32_t size_mib);
bool disk_delete_partition_mbr(int index, int number);
bool disk_format_partition_exfat(int index, int number, const char *label);
bool disk_install_tree_partition(int index, int number, const char *username);
bool disk_install_efi_bootloader(int index, int system_part_number,
                                 bool make_first);
bool disk_efi_boot_available(int index, int system_part_number);

// Nome leggibile del kind ("empty", "exfat", "mbr", "unknown").
const char *disk_kind_str(disk_kind_t kind);

// Ultima fase raggiunta da disk_install_tree ("mount", "top-dirs", ...,
// "copy <nome>"). Stringa vuota se mai partito. Serve alla pagina di errore.
const char *disk_install_error(void);

// True se l'unita' ospita il filesystem di sistema montato (mai formattare!).
bool disk_is_system(int index);
bool disk_is_system_partition(int index, int number);

// Formatta il disco con layout AVVIABILE: MBR a LBA0 (codice GRUB +
// 1 partizione 07) + gap LBA1..2047 per core.img + exFAT in partizione.
// Rifiuta cdrom, dischi assenti, disco di sistema, dischi <4MB, label vuote.
bool disk_format(int index, const char *label);

// Costruisce l'albero FireLoom sul disco (gia' exFAT):
// boot/ system/ programs/ user/ temp/ var/ + config + copia *.py di esempio.
// username: 1-15 char [a-z0-9_-] per user/<nome>/{documents,desktop,settings.conf}.
bool disk_install_tree(int index, const char *username);

// Eccezione live per DOOM: se il disco di sistema NON e' installato e manca
// program/doom/ (launcher + WAD), lo crea dal blob incorporato. Best effort,
// silenzioso se presente o se la scrittura fallisce. Solo Doom, nient'altro.
void disk_ensure_live_doom(void);
