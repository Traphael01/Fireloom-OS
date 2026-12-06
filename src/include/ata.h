// Fire Loom ATA/IDE Disk Driver
// Enumera fino a 4 dischi (primary/secondary x master/slave), con modello,
// seriale, LBA48 e rilevamento ATAPI (CD-ROM). Il disco di sistema resta
// l'unita' 0; le vecchie API single-drive sono wrapper su di essa.
#pragma once

#include <stdint.h>
#include <stdbool.h>

// ATA ports (primary/secondary controller)
#define ATA_PRIMARY_IO   0x1F0
#define ATA_SECONDARY_IO 0x170

// Registri (offset dalla base IO)
#define ATA_REG_DATA      0
#define ATA_REG_ERROR     1
#define ATA_REG_SECCOUNT  2
#define ATA_REG_LBA_LOW   3
#define ATA_REG_LBA_MID   4
#define ATA_REG_LBA_HIGH  5
#define ATA_REG_DRIVE     6
#define ATA_REG_STATUS    7
#define ATA_REG_COMMAND   7

// Compatibilita': alias dei vecchi nomi sul primary
#define ATA_PRIMARY_DATA     ATA_PRIMARY_IO
#define ATA_PRIMARY_ERROR    (ATA_PRIMARY_IO+1)
#define ATA_PRIMARY_SECCOUNT (ATA_PRIMARY_IO+2)
#define ATA_PRIMARY_LBA_LOW  (ATA_PRIMARY_IO+3)
#define ATA_PRIMARY_LBA_MID  (ATA_PRIMARY_IO+4)
#define ATA_PRIMARY_LBA_HIGH (ATA_PRIMARY_IO+5)
#define ATA_PRIMARY_DRIVE    (ATA_PRIMARY_IO+6)
#define ATA_PRIMARY_STATUS   (ATA_PRIMARY_IO+7)
#define ATA_PRIMARY_COMMAND  (ATA_PRIMARY_IO+7)

// ATA commands
#define ATA_CMD_READ_PIO     0x20
#define ATA_CMD_READ_PIO_EXT 0x24
#define ATA_CMD_WRITE_PIO    0x30
#define ATA_CMD_WRITE_PIO_EXT 0x34
#define ATA_CMD_CACHE_FLUSH  0xE7
#define ATA_CMD_CACHE_FLUSH_EXT 0xEA
#define ATA_CMD_IDENTIFY     0xEC
#define ATA_CMD_IDENTIFY_PACKET 0xA1

// ATA status bits
#define ATA_SR_BSY  0x80
#define ATA_SR_DRDY 0x40
#define ATA_SR_DF   0x20
#define ATA_SR_DSC  0x10
#define ATA_SR_DRQ  0x08
#define ATA_SR_CORR 0x04
#define ATA_SR_IDX  0x02
#define ATA_SR_ERR  0x01

#define ATA_MAX_DRIVES 16
#define ATA_IDE_DRIVES 4

typedef bool (*ata_rw_fn)(void *ctx, uint64_t lba, uint8_t count, uint8_t *buffer);

// Disk info
typedef struct
{
    bool present;
    bool is_cdrom;   // ATAPI (CD/DVD-ROM): non formattabile
    uint8_t bus;     // 0=primary, 1=secondary
    uint8_t slave;   // 0=master, 1=slave
    bool lba48;
    uint64_t sectors; // settori totali da 512B (0 se cdrom/sconosciuti)
    uint16_t cylinders;
    uint16_t heads;
    uint16_t sectors_per_track;
    char model[41];  // stringa IDENTIFY, sempre NUL-terminata
    char serial[21];
} ata_drive_t;

// Initialize ATA: rileva tutti i dischi. Ritorna true se l'unita' 0 esiste.
bool ata_init(void);

// Registra un drive esterno (es. AHCI/NVMe). Ritorna l'indice o -1 se pieno.
int ata_register_external_drive(const ata_drive_t *info,
                                ata_rw_fn read_fn, ata_rw_fn write_fn, void *ctx);

// Quanti slot (sempre ATA_MAX_DRIVES) / info per indice 0..ATA_MAX_DRIVES-1
ata_drive_t *ata_get_drive_at(int index);

// I/O su unita' arbitraria (lba a 64 bit, count 1..255)
bool ata_read_sectors_on(int index, uint64_t lba, uint8_t count, uint8_t *buffer);
bool ata_write_sectors_on(int index, uint64_t lba, uint8_t count, uint8_t *buffer);

// Vecchia API single-drive (unita' 0, LBA28)
bool ata_read_sectors(uint32_t lba, uint8_t count, uint8_t *buffer);
bool ata_write_sectors(uint32_t lba, uint8_t count, uint8_t *buffer);
ata_drive_t *ata_get_drive(void);
