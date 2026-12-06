// Fire Loom exFAT - Simplified Implementation
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// exFAT signature
#define EXFAT_SIGNATURE "EXFAT   "
#define EXFAT_OEM_ID 0x4558464154 // "EXFAT"

// Sector sizes
#define EXFAT_SECTOR_SIZE 512
#define EXFAT_MIN_CLUSTER 2

// Entry types
#define EXFAT_TYPE_VOLUME_LABEL 0x83
#define EXFAT_TYPE_BITMAP 0x81
#define EXFAT_TYPE_UPCASE 0x82
#define EXFAT_TYPE_FILE 0x85
#define EXFAT_TYPE_STREAM 0xC0
#define EXFAT_TYPE_FILENAME 0xC1
#define EXFAT_TYPE_END 0x00

// File attributes
#define EXFAT_ATTR_DIRECTORY 0x10
#define EXFAT_ATTR_ARCHIVE 0x20

// Boot Sector (simplified)
typedef struct
{
    uint8_t jump_boot[3];              // Jump instruction
    char fs_name[8];                   // "EXFAT   "
    uint8_t zero[53];                  // Must be zero
    uint64_t partition_offset;         // Partition offset (sectors)
    uint64_t volume_length;            // Volume length (sectors)
    uint32_t fat_offset;               // FAT offset (sectors)
    uint32_t fat_length;               // FAT length (sectors)
    uint32_t cluster_heap_offset;      // Cluster heap offset (sectors)
    uint32_t cluster_count;            // Total clusters
    uint32_t root_dir_cluster;         // Root directory cluster
    uint32_t volume_serial;            // Volume serial number
    uint16_t fs_version;               // FS version (0x0100)
    uint16_t volume_flags;             // Volume flags
    uint8_t bytes_per_sector_shift;    // Log2(bytes per sector)
    uint8_t sectors_per_cluster_shift; // Log2(sectors per cluster)
    uint8_t num_fats;                  // Number of FATs (1 or 2)
    uint8_t drive_select;              // Drive select
    uint8_t percent_in_use;            // Percent in use
    uint8_t reserved[7];               // Reserved
    uint8_t boot_code[390];            // Boot code
    uint16_t boot_signature;           // 0xAA55
} __attribute__((packed)) exfat_boot_sector_t;

// Directory Entry (generic)
typedef struct
{
    uint8_t type;     // Entry type
    uint8_t data[31]; // Entry data
} __attribute__((packed)) exfat_dentry_t;

// File Directory Entry
typedef struct
{
    uint8_t type;          // 0x85
    uint8_t num_secondary; // Number of secondary entries
    uint16_t checksum;     // Checksum
    uint16_t attributes;   // File attributes
    uint16_t reserved1;
    uint32_t create_time;   // Create timestamp
    uint32_t modify_time;   // Modify timestamp
    uint32_t access_time;   // Access timestamp
    uint8_t create_time_cs; // Create centisecond
    uint8_t modify_time_cs; // Modify centisecond
    uint8_t create_tz;      // Create timezone
    uint8_t modify_tz;      // Modify timezone
    uint8_t access_tz;      // Access timezone
    uint8_t reserved2[7];
} __attribute__((packed)) exfat_file_dentry_t;

// Stream Extension Entry
typedef struct
{
    uint8_t type;  // 0xC0
    uint8_t flags; // Flags
    uint8_t reserved1;
    uint8_t name_length; // Name length
    uint16_t name_hash;  // Name hash
    uint16_t reserved2;
    uint64_t valid_data_length; // Valid data length
    uint32_t reserved3;
    uint32_t first_cluster; // First cluster
    uint64_t data_length;   // Data length
} __attribute__((packed)) exfat_stream_dentry_t;

// File Name Entry
typedef struct
{
    uint8_t type;      // 0xC1
    uint8_t flags;     // Flags
    uint16_t name[15]; // Unicode name (15 chars)
} __attribute__((packed)) exfat_name_dentry_t;

// exFAT mount info
typedef struct
{
    exfat_boot_sector_t boot; // Boot sector
    uint8_t *disk_buffer;     // Disk buffer (RAMFS simulation)
    uint32_t disk_size;       // Disk size
    uint32_t cluster_size;    // Cluster size in bytes
    int drive;                // indice disco ATA (0 = sistema)
    uint64_t base_lba;        // offset volume: 0 (superfloppy) o inizio partizione
    bool mounted;             // Mounted flag
} exfat_mount_t;

// File info
typedef struct
{
    char name[256];         // File name
    uint64_t size;          // File size
    uint32_t first_cluster; // First cluster
    uint16_t attributes;    // Attributes
    bool is_directory;      // Is directory?
} exfat_file_info_t;

// exFAT operations
bool exfat_mount(exfat_mount_t *mount);
bool exfat_mount_on(exfat_mount_t *mount, int drive);
bool exfat_mount_at(exfat_mount_t *mount, int drive, uint64_t base_lba);
void exfat_unmount(exfat_mount_t *mount);
int exfat_read_dir(exfat_mount_t *mount, uint32_t cluster, exfat_file_info_t *files, int max_files);
int exfat_read_file(exfat_mount_t *mount, exfat_file_info_t *file, uint8_t *buffer, uint32_t size);
// Legge un pezzo di file a partire da offset (64 bit): per file oltre i 4GB
// e per lo streaming senza allocare tutto in RAM. Ritorna i byte letti.
uint64_t exfat_read_file_at(exfat_mount_t *mount, exfat_file_info_t *file,
                            uint64_t offset, uint8_t *buffer, uint64_t size);
bool exfat_find_file(exfat_mount_t *mount, const char *path, exfat_file_info_t *file);
bool exfat_write_file(exfat_mount_t *mount, const char *name, const uint8_t *data, uint32_t size);
bool exfat_write_file_in(exfat_mount_t *mount, uint32_t dir_cluster, const char *name, const uint8_t *data, uint32_t size);
bool exfat_delete_file(exfat_mount_t *mount, const char *name);
bool exfat_delete_file_in(exfat_mount_t *mount, uint32_t dir_cluster, const char *name);
bool exfat_create_dir(exfat_mount_t *mount, const char *name);
bool exfat_create_dir_in(exfat_mount_t *mount, uint32_t dir_cluster, const char *name);
bool exfat_find_in(exfat_mount_t *mount, uint32_t dir_cluster, const char *name, exfat_file_info_t *file);
bool exfat_resolve_path(exfat_mount_t *mount, uint32_t start_cluster, const char *path, uint32_t *out_dir_cluster, char *out_name, size_t out_size);
bool exfat_rename(exfat_mount_t *mount, uint32_t dir_cluster, const char *old_name, const char *new_name);
bool exfat_move(exfat_mount_t *mount, uint32_t src_dir, const char *name, uint32_t dst_dir);
uint32_t exfat_free_clusters(exfat_mount_t *mount);
