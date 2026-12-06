// Fire Loom ATA Driver Implementation — 4 dischi, LBA48, ATAPI.
#include "ata.h"
#include "ahci.h"
#include "nvme.h"
#include "io.h"
#include "string.h"

typedef struct {
    bool external;
    ata_rw_fn read_fn;
    ata_rw_fn write_fn;
    void *ctx;
} ata_backend_t;

static ata_drive_t ata_drives[ATA_MAX_DRIVES] = {{0}};
static ata_backend_t ata_backends[ATA_MAX_DRIVES] = {{0}};

static const uint16_t ata_io_base[2] = {ATA_PRIMARY_IO, ATA_SECONDARY_IO};

// Su hardware reale il controller IDE legacy spesso non esiste (AHCI/NVMe):
// il bus fluttua a 0xFF e le attese senza timeout appenderebbero il boot.
// Ogni attesa quindi ha un timeout e ritorna false in caso di assenza/errore.
#define ATA_TIMEOUT_LOOPS 1000000u

static inline uint16_t ata_reg(int bus, int reg)
{
    return (uint16_t)(ata_io_base[bus] + reg);
}

static bool ata_wait_bsy_on(int bus)
{
    for (uint32_t i = 0; i < ATA_TIMEOUT_LOOPS; i++)
    {
        if ((inb(ata_reg(bus, ATA_REG_STATUS)) & ATA_SR_BSY) == 0)
            return true;
    }
    return false;
}

static bool ata_wait_drq_on(int bus)
{
    for (uint32_t i = 0; i < ATA_TIMEOUT_LOOPS; i++)
    {
        uint8_t status = inb(ata_reg(bus, ATA_REG_STATUS));
        if (status & ATA_SR_ERR)
            return false;
        if ((status & ATA_SR_BSY) == 0 && (status & ATA_SR_DRQ))
            return true;
    }
    return false;
}

// Copia una stringa IDENTIFY (word-swapped) in un buffer ASCII NUL-terminato.
static void ata_copy_ident_string(const uint16_t *identify, int first_word,
                                  int word_count, char *out, int out_size)
{
    int pos = 0;
    for (int i = 0; i < word_count && pos + 2 < out_size; i++)
    {
        uint16_t w = identify[first_word + i];
        out[pos++] = (char)(w >> 8);
        out[pos++] = (char)(w & 0xFF);
    }
    out[pos < out_size ? pos : out_size - 1] = '\0';
    // Taglia gli spazi finali (padding IDENTIFY)
    while (pos > 0 && out[pos - 1] == ' ')
        out[--pos] = '\0';
}

// Rileva un singolo disco. Ritorna true se presente (ATA o ATAPI).
static bool ata_probe(int index)
{
    ata_drive_t *d = &ata_drives[index];
    int bus = index / 2;
    int slave = index % 2;
    d->bus = (uint8_t)bus;
    d->slave = (uint8_t)slave;

    // Select drive (LBA mode bit per IDENTIFY)
    outb(ata_reg(bus, ATA_REG_DRIVE), (uint8_t)(0xE0 | (slave << 4)));

    for (int i = 0; i < 1000; i++)
        inb(ata_reg(bus, ATA_REG_STATUS));

    outb(ata_reg(bus, ATA_REG_COMMAND), ATA_CMD_IDENTIFY);

    uint8_t status = inb(ata_reg(bus, ATA_REG_STATUS));
    if (status == 0 || status == 0xFF)
    {
        d->present = false;
        return false;
    }

    // Firma ATAPI? (mid=0x14, high=0xEB): e' un CD-ROM, non un disco ATA.
    uint8_t mid = inb(ata_reg(bus, ATA_REG_LBA_MID));
    uint8_t high = inb(ata_reg(bus, ATA_REG_LBA_HIGH));
    bool atapi_sig = (mid == 0x14 && high == 0xEB) ||
                     (mid == 0x69 && high == 0x96);

    uint8_t cmd = atapi_sig ? ATA_CMD_IDENTIFY_PACKET : ATA_CMD_IDENTIFY;
    if (atapi_sig)
    {
        outb(ata_reg(bus, ATA_REG_DRIVE), (uint8_t)(0xE0 | (slave << 4)));
        outb(ata_reg(bus, ATA_REG_COMMAND), ATA_CMD_IDENTIFY_PACKET);
        status = inb(ata_reg(bus, ATA_REG_STATUS));
        if (status == 0 || status == 0xFF)
        {
            d->present = false;
            return false;
        }
        (void)cmd;
    }

    if (!ata_wait_bsy_on(bus))
    {
        d->present = false;
        return false;
    }
    if (inb(ata_reg(bus, ATA_REG_STATUS)) & ATA_SR_ERR)
    {
        d->present = false;
        return false;
    }
    if (!ata_wait_drq_on(bus))
    {
        d->present = false;
        return false;
    }

    uint16_t identify[256] = {0};
    for (int i = 0; i < 256; i++)
        identify[i] = inw(ata_reg(bus, ATA_REG_DATA));

    d->present = true;
    d->is_cdrom = atapi_sig;
    ata_copy_ident_string(identify, 27, 20, d->model, sizeof(d->model));
    ata_copy_ident_string(identify, 10, 10, d->serial, sizeof(d->serial));

    if (atapi_sig)
    {
        d->sectors = 0;
        d->lba48 = false;
        return true;
    }

    d->cylinders = identify[1];
    d->heads = identify[3];
    d->sectors_per_track = identify[6];

    // LBA48 se supportato (word 83, bit 10), altrimenti LBA28 (word 60-61)
    if (identify[83] & (1u << 10))
    {
        uint64_t sectors = 0;
        memcpy(&sectors, &identify[100], sizeof(uint64_t));
        d->sectors = sectors;
        d->lba48 = true;
    }
    else
    {
        uint32_t sectors = 0;
        memcpy(&sectors, &identify[60], sizeof(uint32_t));
        d->sectors = sectors;
        d->lba48 = false;
    }
    return true;
}

int ata_register_external_drive(const ata_drive_t *info,
                                ata_rw_fn read_fn, ata_rw_fn write_fn, void *ctx)
{
    if (!info || !info->present || !read_fn) return -1;
    for (int i = 0; i < ATA_MAX_DRIVES; ++i) {
        if (!ata_drives[i].present) {
            ata_drives[i] = *info;
            ata_drives[i].present = true;
            ata_backends[i].external = true;
            ata_backends[i].read_fn = read_fn;
            ata_backends[i].write_fn = write_fn;
            ata_backends[i].ctx = ctx;
            return i;
        }
    }
    return -1;
}

bool ata_init(void)
{
    for (int i = 0; i < ATA_MAX_DRIVES; i++)
    {
        ata_drives[i].present = false;
        ata_drives[i].model[0] = '\0';
        ata_drives[i].serial[0] = '\0';
        ata_backends[i].external = false;
        ata_backends[i].read_fn = NULL;
        ata_backends[i].write_fn = NULL;
        ata_backends[i].ctx = NULL;
    }
    for (int i = 0; i < ATA_IDE_DRIVES; i++)
        ata_probe(i);

    ahci_init();
    nvme_init();

    for (int i = 0; i < ATA_MAX_DRIVES; i++) {
        if (ata_drives[i].present && !ata_drives[i].is_cdrom)
            return true;
    }
    return false;
}

ata_drive_t *ata_get_drive_at(int index)
{
    if (index < 0 || index >= ATA_MAX_DRIVES)
        return NULL;
    return &ata_drives[index];
}

// I/O su unita' arbitraria. Usa LBA48 quando serve (dischi >128GiB),
// altrimenti il classico LBA28.
bool ata_read_sectors_on(int index, uint64_t lba, uint8_t count, uint8_t *buffer)
{
    if (index < 0 || index >= ATA_MAX_DRIVES || !buffer || count == 0)
        return false;
    ata_drive_t *d = &ata_drives[index];
    if (!d->present || d->is_cdrom)
        return false;
    if (ata_backends[index].external)
        return ata_backends[index].read_fn
            ? ata_backends[index].read_fn(ata_backends[index].ctx, lba, count, buffer)
            : false;

    int bus = d->bus;
    bool ext = d->lba48 && (lba + count > 0x0FFFFFFFu);

    if (!ata_wait_bsy_on(bus))
        return false;

    if (ext)
    {
        outb(ata_reg(bus, ATA_REG_DRIVE), (uint8_t)(0xE0 | (d->slave << 4)));
        outb(ata_reg(bus, ATA_REG_SECCOUNT), 0);           // count high = 0
        outb(ata_reg(bus, ATA_REG_LBA_LOW), (uint8_t)(lba >> 24));
        outb(ata_reg(bus, ATA_REG_LBA_MID), (uint8_t)(lba >> 32));
        outb(ata_reg(bus, ATA_REG_LBA_HIGH), (uint8_t)(lba >> 40));
        outb(ata_reg(bus, ATA_REG_SECCOUNT), count);
        outb(ata_reg(bus, ATA_REG_LBA_LOW), (uint8_t)lba);
        outb(ata_reg(bus, ATA_REG_LBA_MID), (uint8_t)(lba >> 8));
        outb(ata_reg(bus, ATA_REG_LBA_HIGH), (uint8_t)(lba >> 16));
        outb(ata_reg(bus, ATA_REG_COMMAND), ATA_CMD_READ_PIO_EXT);
    }
    else
    {
        if (lba > 0x0FFFFFFFu)
            return false;
        uint32_t l = (uint32_t)lba;
        outb(ata_reg(bus, ATA_REG_DRIVE), (uint8_t)(0xE0 | (d->slave << 4) | ((l >> 24) & 0x0F)));
        outb(ata_reg(bus, ATA_REG_SECCOUNT), count);
        outb(ata_reg(bus, ATA_REG_LBA_LOW), (uint8_t)l);
        outb(ata_reg(bus, ATA_REG_LBA_MID), (uint8_t)(l >> 8));
        outb(ata_reg(bus, ATA_REG_LBA_HIGH), (uint8_t)(l >> 16));
        outb(ata_reg(bus, ATA_REG_COMMAND), ATA_CMD_READ_PIO);
    }

    uint16_t *buf = (uint16_t *)buffer;
    for (int s = 0; s < count; s++)
    {
        if (!ata_wait_drq_on(bus))
            return false;
        for (int i = 0; i < 256; i++)
            buf[s * 256 + i] = inw(ata_reg(bus, ATA_REG_DATA));
    }
    return true;
}

bool ata_write_sectors_on(int index, uint64_t lba, uint8_t count, uint8_t *buffer)
{
    if (index < 0 || index >= ATA_MAX_DRIVES || !buffer || count == 0)
        return false;
    ata_drive_t *d = &ata_drives[index];
    if (!d->present || d->is_cdrom)
        return false;
    if (ata_backends[index].external)
        return ata_backends[index].write_fn
            ? ata_backends[index].write_fn(ata_backends[index].ctx, lba, count, buffer)
            : false;

    int bus = d->bus;
    bool ext = d->lba48 && (lba + count > 0x0FFFFFFFu);

    if (!ata_wait_bsy_on(bus))
        return false;

    if (ext)
    {
        outb(ata_reg(bus, ATA_REG_DRIVE), (uint8_t)(0xE0 | (d->slave << 4)));
        outb(ata_reg(bus, ATA_REG_SECCOUNT), 0);
        outb(ata_reg(bus, ATA_REG_LBA_LOW), (uint8_t)(lba >> 24));
        outb(ata_reg(bus, ATA_REG_LBA_MID), (uint8_t)(lba >> 32));
        outb(ata_reg(bus, ATA_REG_LBA_HIGH), (uint8_t)(lba >> 40));
        outb(ata_reg(bus, ATA_REG_SECCOUNT), count);
        outb(ata_reg(bus, ATA_REG_LBA_LOW), (uint8_t)lba);
        outb(ata_reg(bus, ATA_REG_LBA_MID), (uint8_t)(lba >> 8));
        outb(ata_reg(bus, ATA_REG_LBA_HIGH), (uint8_t)(lba >> 16));
        outb(ata_reg(bus, ATA_REG_COMMAND), ATA_CMD_WRITE_PIO_EXT);
    }
    else
    {
        if (lba > 0x0FFFFFFFu)
            return false;
        uint32_t l = (uint32_t)lba;
        outb(ata_reg(bus, ATA_REG_DRIVE), (uint8_t)(0xE0 | (d->slave << 4) | ((l >> 24) & 0x0F)));
        outb(ata_reg(bus, ATA_REG_SECCOUNT), count);
        outb(ata_reg(bus, ATA_REG_LBA_LOW), (uint8_t)l);
        outb(ata_reg(bus, ATA_REG_LBA_MID), (uint8_t)(l >> 8));
        outb(ata_reg(bus, ATA_REG_LBA_HIGH), (uint8_t)(l >> 16));
        outb(ata_reg(bus, ATA_REG_COMMAND), ATA_CMD_WRITE_PIO);
    }

    uint16_t *buf = (uint16_t *)buffer;
    for (int s = 0; s < count; s++)
    {
        if (!ata_wait_drq_on(bus))
            return false;
        for (int i = 0; i < 256; i++)
            outw(ata_reg(bus, ATA_REG_DATA), buf[s * 256 + i]);
    }

    outb(ata_reg(bus, ATA_REG_COMMAND),
         ext ? ATA_CMD_CACHE_FLUSH_EXT : ATA_CMD_CACHE_FLUSH);
    if (!ata_wait_bsy_on(bus))
        return false;
    return true;
}

// ─── Vecchia API single-drive (unita' 0) ─────────────────────────────────────
bool ata_read_sectors(uint32_t lba, uint8_t count, uint8_t *buffer)
{
    return ata_read_sectors_on(0, lba, count, buffer);
}

bool ata_write_sectors(uint32_t lba, uint8_t count, uint8_t *buffer)
{
    return ata_write_sectors_on(0, lba, count, buffer);
}

ata_drive_t *ata_get_drive(void)
{
    return &ata_drives[0];
}
