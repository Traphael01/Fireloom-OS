#include "fat32.h"
#include "ata.h"
#include "malloc.h"
#include "string.h"

#define FAT32_SECTOR 512u
#define FAT32_EOC 0x0FFFFFFFu
#define FAT32_EOC_MIN 0x0FFFFFF8u

typedef struct {
    int drive;
    uint64_t base;
    uint64_t part_sectors;
    uint32_t total_sectors;
    uint32_t fat_sectors;
    uint32_t fat_start;
    uint32_t data_start;
    uint32_t clusters;
    uint32_t root_cluster;
    uint32_t spc;
    uint8_t fats;
    uint32_t hint;
} fat32_t;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static bool sec_read(fat32_t *v, uint32_t rel, uint8_t *b)
{
    return rel < v->total_sectors && ata_read_sectors_on(v->drive, v->base + rel, 1, b);
}

static bool sec_write(fat32_t *v, uint32_t rel, uint8_t *b)
{
    return rel < v->total_sectors && ata_write_sectors_on(v->drive, v->base + rel, 1, b);
}

static bool mount_fat32(fat32_t *v, int drive, uint64_t base, uint64_t sectors)
{
    uint8_t b[512];
    memset(v, 0, sizeof(*v));
    v->drive = drive; v->base = base; v->part_sectors = sectors;
    if (!sectors || !ata_read_sectors_on(drive, base, 1, b) ||
        rd16(b + 510) != 0xAA55 || rd16(b + 11) != 512 ||
        memcmp(b + 82, "FAT32   ", 8) != 0)
        return false;
    uint8_t spc = b[13], fats = b[16];
    uint16_t reserved = rd16(b + 14);
    uint32_t total = rd32(b + 32), fat_size = rd32(b + 36);
    uint32_t root = rd32(b + 44);
    if (!spc || spc > 128 || (spc & (spc - 1)) || !reserved ||
        !fats || fats > 2 || !fat_size || !root ||
        total > sectors || total < reserved + (uint64_t)fats * fat_size + 8)
        return false;
    v->total_sectors = total;
    v->fat_sectors = fat_size;
    v->fat_start = reserved;
    v->data_start = reserved + (uint32_t)fats * fat_size;
    v->clusters = (total - v->data_start) / spc;
    v->root_cluster = root;
    v->spc = spc;
    v->fats = fats;
    v->hint = 2;
    return v->clusters >= 65525 && root < v->clusters + 2;
}

static bool fat_get(fat32_t *v, uint32_t c, uint32_t *value)
{
    if (c >= v->clusters + 2) return false;
    uint32_t off = c * 4, s = off / 512;
    uint8_t b[512];
    if (s >= v->fat_sectors || !sec_read(v, v->fat_start + s, b)) return false;
    *value = rd32(b + off % 512) & 0x0FFFFFFFu;
    return true;
}

static bool fat_set(fat32_t *v, uint32_t c, uint32_t value)
{
    if (c >= v->clusters + 2) return false;
    uint32_t off = c * 4, s = off / 512, o = off % 512;
    uint8_t b[512];
    if (s >= v->fat_sectors) return false;
    for (uint8_t f = 0; f < v->fats; ++f)
    {
        uint32_t lba = v->fat_start + (uint32_t)f * v->fat_sectors + s;
        if (!sec_read(v, lba, b)) return false;
        uint32_t old = rd32(b + o);
        wr32(b + o, (old & 0xF0000000u) | (value & 0x0FFFFFFFu));
        if (!sec_write(v, lba, b)) return false;
    }
    return true;
}

static bool cluster_zero(fat32_t *v, uint32_t c)
{
    uint8_t b[512]; memset(b, 0, sizeof(b));
    uint32_t lba = v->data_start + (c - 2) * v->spc;
    for (uint32_t s = 0; s < v->spc; ++s)
        if (!sec_write(v, lba + s, b)) return false;
    return true;
}

static uint32_t alloc_cluster(fat32_t *v)
{
    uint32_t start = v->hint < 2 || v->hint >= v->clusters + 2 ? 2 : v->hint;
    for (uint32_t pass = 0; pass < 2; ++pass)
    {
        uint32_t first = pass ? 2 : start;
        uint32_t end = pass ? start : v->clusters + 2;
        for (uint32_t c = first; c < end; ++c)
        {
            uint32_t x;
            if (!fat_get(v, c, &x)) return 0;
            if (x == 0)
            {
                if (!fat_set(v, c, FAT32_EOC) || !cluster_zero(v, c)) return 0;
                v->hint = c + 1;
                return c;
            }
        }
    }
    return 0;
}

static uint32_t entry_cluster(const uint8_t *e)
{
    return ((uint32_t)rd16(e + 20) << 16) | rd16(e + 26);
}

static void set_entry_cluster(uint8_t *e, uint32_t c)
{
    wr16(e + 20, (uint16_t)(c >> 16));
    wr16(e + 26, (uint16_t)c);
}

static bool dir_find(fat32_t *v, uint32_t dir, const char name[11],
                     uint32_t *first_cluster, uint32_t *entry_lba,
                     uint16_t *entry_off, bool *is_dir)
{
    uint32_t c = dir;
    for (uint32_t chain = 0; chain <= v->clusters; ++chain)
    {
        if (c < 2 || c >= v->clusters + 2) return false;
        uint32_t lba = v->data_start + (c - 2) * v->spc;
        uint8_t b[512];
        for (uint32_t s = 0; s < v->spc; ++s)
        {
            if (!sec_read(v, lba + s, b)) return false;
            for (uint16_t off = 0; off < 512; off += 32)
            {
                uint8_t *e = b + off;
                if (e[0] == 0) return false;
                if (e[0] == 0xE5 || e[11] == 0x0F || (e[11] & 0x08)) continue;
                if (memcmp(e, name, 11) == 0)
                {
                    if (first_cluster) *first_cluster = entry_cluster(e);
                    if (entry_lba) *entry_lba = lba + s;
                    if (entry_off) *entry_off = off;
                    if (is_dir) *is_dir = (e[11] & 0x10) != 0;
                    return true;
                }
            }
        }
        uint32_t next;
        if (!fat_get(v, c, &next) || next >= FAT32_EOC_MIN) return false;
        c = next;
    }
    return false;
}

static bool dir_free_slot(fat32_t *v, uint32_t dir,
                          uint32_t *out_lba, uint16_t *out_off)
{
    uint32_t c = dir, prev = 0;
    for (uint32_t chain = 0; chain <= v->clusters; ++chain)
    {
        uint32_t lba = v->data_start + (c - 2) * v->spc;
        uint8_t b[512];
        for (uint32_t s = 0; s < v->spc; ++s)
        {
            if (!sec_read(v, lba + s, b)) return false;
            for (uint16_t off = 0; off < 512; off += 32)
                if (b[off] == 0 || b[off] == 0xE5)
                { *out_lba = lba + s; *out_off = off; return true; }
        }
        uint32_t next;
        if (!fat_get(v, c, &next)) return false;
        if (next >= FAT32_EOC_MIN)
        {
            prev = c;
            uint32_t added = alloc_cluster(v);
            if (!added || !fat_set(v, prev, added)) return false;
            *out_lba = v->data_start + (added - 2) * v->spc;
            *out_off = 0;
            return true;
        }
        c = next;
    }
    return false;
}

static bool dir_make(fat32_t *v, uint32_t parent, const char name[11],
                     uint32_t *out_cluster)
{
    uint32_t c; bool is_dir;
    if (dir_find(v, parent, name, &c, NULL, NULL, &is_dir))
    { if (!is_dir) return false; *out_cluster = c; return true; }
    c = alloc_cluster(v);
    if (!c) return false;
    uint32_t lba; uint16_t off;
    if (!dir_free_slot(v, parent, &lba, &off)) return false;
    uint8_t b[512];
    if (!sec_read(v, lba, b)) return false;
    uint8_t *e = b + off; memset(e, 0, 32);
    memcpy(e, name, 11); e[11] = 0x10;
    set_entry_cluster(e, c);
    if (!sec_write(v, lba, b)) return false;
    *out_cluster = c;
    return true;
}

static bool free_chain(fat32_t *v, uint32_t c)
{
    for (uint32_t i = 0; c >= 2 && c < v->clusters + 2 && i <= v->clusters; ++i)
    {
        uint32_t next;
        if (!fat_get(v, c, &next) || !fat_set(v, c, 0)) return false;
        if (next >= FAT32_EOC_MIN) return true;
        c = next;
    }
    return c < 2 || c >= v->clusters + 2;
}

static bool file_write(fat32_t *v, uint32_t dir, const char name[11],
                       const uint8_t *data, size_t size)
{
    uint32_t oldc, oldlba; uint16_t oldoff; bool is_dir;
    if (dir_find(v, dir, name, &oldc, &oldlba, &oldoff, &is_dir))
    {
        if (is_dir) return false;
        if (!free_chain(v, oldc)) return false;
        uint8_t oldsec[512];
        if (!sec_read(v, oldlba, oldsec)) return false;
        oldsec[oldoff] = 0xE5;
        if (!sec_write(v, oldlba, oldsec)) return false;
    }
    uint32_t slot_lba; uint16_t slot_off;
    if (!dir_free_slot(v, dir, &slot_lba, &slot_off)) return false;
    uint32_t first = 0, prev = 0;
    size_t done = 0;
    while (done < size)
    {
        uint32_t c = alloc_cluster(v);
        if (!c) { if (first) free_chain(v, first); return false; }
        if (!first) first = c;
        if (prev && !fat_set(v, prev, c)) return false;
        uint32_t lba = v->data_start + (c - 2) * v->spc;
        for (uint32_t s = 0; s < v->spc; ++s)
        {
            uint8_t b[512]; memset(b, 0, sizeof(b));
            size_t n = size - done;
            if (n > 512) n = 512;
            if (n) memcpy(b, data + done, n);
            if (!sec_write(v, lba + s, b)) return false;
            done += n;
            if (done >= size) break;
        }
        prev = c;
    }
    uint8_t b[512];
    if (!sec_read(v, slot_lba, b)) return false;
    uint8_t *e = b + slot_off; memset(e, 0, 32);
    memcpy(e, name, 11); e[11] = 0x20;
    set_entry_cluster(e, first);
    wr32(e + 28, (uint32_t)size);
    return sec_write(v, slot_lba, b);
}

bool fat32_install_fireloom_efi(int drive, uint64_t partition_lba,
                                uint64_t partition_sectors,
                                const uint8_t *image, size_t image_size)
{
    static const char efi_name[11] = {'E','F','I',' ',' ',' ',' ',' ',' ',' ',' '};
    static const char fl_name[11] = {'F','I','R','E','L','O','O','M',' ',' ',' '};
    static const char grub_name[11] = {'G','R','U','B','X','6','4',' ','E','F','I'};
    fat32_t v; uint32_t efi, fireloom;
    if (!image || !image_size || image_size > 16u * 1024u * 1024u ||
        !mount_fat32(&v, drive, partition_lba, partition_sectors)) return false;
    // Le ESP nuove sono normalmente vuote: crea EFI/ e FIRELOOM/ quando
    // mancano, mantenendole se erano gia' presenti.
    if (!dir_make(&v, v.root_cluster, efi_name, &efi) ||
        !dir_make(&v, efi, fl_name, &fireloom)) return false;
    return file_write(&v, fireloom, grub_name, image, image_size);
}
