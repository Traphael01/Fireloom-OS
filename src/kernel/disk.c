// Fire Loom disk toolkit — implementazione.
#include "disk.h"
#include "fat32.h"
#include "efi_boot.h"
#include "ata.h"
#include "exfat.h"
#include "malloc.h"
#include "string.h"
#include "libc/stdio.h"
#include "print.h"

extern exfat_mount_t global_exfat;
extern bool exfat_available;

// ─── probe ────────────────────────────────────────────────────────────────────
const char *disk_kind_str(disk_kind_t kind)
{
    switch (kind)
    {
    case DISK_EMPTY: return "empty";
    case DISK_EXFAT: return "exfat";
    case DISK_MBR:   return "mbr";
    default:         return "unknown";
    }
}

bool disk_is_system(int index)
{
    return exfat_available && global_exfat.mounted && global_exfat.drive == index;
}

bool disk_is_system_partition(int index, int number)
{
    if (!exfat_available || !global_exfat.mounted ||
        global_exfat.drive != index)
        return false;
    disk_partition_t part;
    return disk_partition_info(index, number, &part) &&
           part.first_sector == global_exfat.base_lba;
}

bool disk_probe(int index, disk_probe_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    ata_drive_t *d = ata_get_drive_at(index);
    if (!d || !d->present) return false;

    out->present = true;
    out->is_cdrom = d->is_cdrom;
    out->sectors = d->sectors;
    {
        int i = 0;
        while (d->model[i] && i < 40) { out->model[i] = d->model[i]; i++; }
        out->model[i] = '\0';
    }
    if (d->is_cdrom)
    {
        out->kind = DISK_UNKNOWN;
        return true;
    }

    uint8_t sec[512];
    if (!ata_read_sectors_on(index, 0, 1, sec))
    {
        out->kind = DISK_UNKNOWN;
        return true;
    }

    // Tutto zeri? Disco vuoto.
    bool allzero = true;
    for (int i = 0; i < 512; i++)
        if (sec[i]) { allzero = false; break; }
    if (allzero) { out->kind = DISK_EMPTY; return true; }

    // Risolvi base volume: 0 (superfloppy exFAT a LBA0) oppure
    // inizio partizione 07 (MBR creato dall'installer, avviabile).
    uint64_t base = 0;
    bool have_vol = false;
    if (memcmp(sec + 3, "EXFAT   ", 8) == 0 &&
        sec[510] == 0x55 && sec[511] == 0xAA)
    {
        base = 0;
        have_vol = true;
    }
    else if (sec[510] == 0x55 && sec[511] == 0xAA)
    {
        // MBR: cerca partizione tipo 07 con VBR exFAT valido.
        for (int p = 0; p < 4; p++)
        {
            uint8_t *e = sec + 446 + p * 16;
            if (e[4] != 0x07) continue;
            uint32_t st = 0, ln = 0;
            memcpy(&st, e + 8, 4);
            memcpy(&ln, e + 12, 4);
            if (!st || !ln) continue;
            uint8_t vbr[512];
            if (!ata_read_sectors_on(index, st, 1, vbr)) continue;
            if (memcmp(vbr + 3, "EXFAT   ", 8) != 0) continue;
            if (vbr[510] != 0x55 || vbr[511] != 0xAA) continue;
            base = st;
            out->part_start = st;
            out->part_sectors = ln;
            have_vol = true;
            break;
        }
        if (!have_vol)
        {
            // MBR senza partizione exFAT: riporta come prima.
            out->kind = DISK_MBR;
            for (int p = 0; p < 4; p++)
            {
                uint8_t *e = sec + 446 + p * 16;
                if (e[4] != 0)
                {
                    uint32_t st = 0, ln = 0;
                    memcpy(&st, e + 8, 4);
                    memcpy(&ln, e + 12, 4);
                    out->part_start = st;
                    out->part_sectors = ln;
                    break;
                }
            }
            return true;
        }
    }
    else
    {
        out->kind = DISK_UNKNOWN;
        return true;
    }

    if (have_vol)
    {
        out->kind = DISK_EXFAT;
        // Cerca la label (entry 0x83) nel root dir, se leggibile.
        exfat_mount_t m;
        memset(&m, 0, sizeof(m));
        if (exfat_mount_on(&m, index))
        {
            uint32_t root = m.boot.root_dir_cluster;
            uint32_t sft = m.boot.sectors_per_cluster_shift;
            uint32_t heap = m.boot.cluster_heap_offset;
            uint32_t nsec = 1u << sft;
            uint8_t *cl = (uint8_t *)malloc((size_t)nsec * 512);
            if (cl)
            {
                uint32_t lba = heap + (root - 2) * nsec;
                bool done = false;
                for (uint32_t s = 0; s < nsec && !done; s++)
                {
                    if (!ata_read_sectors_on(index, base + lba + s, 1, cl + (size_t)s * 512))
                        break;
                }
                for (uint32_t i = 0; i + 32 <= (uint32_t)nsec * 512; i += 32)
                {
                    uint8_t *e = cl + i;
                    if (e[0] == 0x00) break;
                    if (e[0] == 0x83 && e[1] <= 22)
                    {
                        int li = 0;
                        for (int k = 0; k < e[1] && li < 31; k++)
                        {
                            uint16_t wc = (uint16_t)e[2 + k * 2] |
                                          ((uint16_t)e[3 + k * 2] << 8);
                            if (wc == 0) break;
                            out->label[li++] = (wc < 128) ? (char)wc : '?';
                        }
                        out->label[li] = '\0';
                        done = true;
                    }
                }
                free(cl);
            }
            exfat_unmount(&m);
        }
        return true;
    }

    out->kind = DISK_UNKNOWN;
    return true;
}

const char *disk_fs_str(disk_fs_t fs)
{
    switch (fs)
    {
    case DISK_FS_EXFAT: return "exFAT";
    case DISK_FS_FAT32: return "FAT32";
    case DISK_FS_NTFS:  return "NTFS";
    case DISK_FS_EXT4:  return "ext4";
    default:            return "sconosciuto";
    }
}

static void wle32(uint8_t *p, uint32_t v);

static disk_fs_t disk_detect_fs(int drive, uint64_t start, uint64_t count)
{
    uint8_t sec[512];
    if (!count || !ata_read_sectors_on(drive, start, 1, sec))
        return DISK_FS_UNKNOWN;
    if (memcmp(sec + 3, "EXFAT   ", 8) == 0 &&
        sec[510] == 0x55 && sec[511] == 0xAA)
        return DISK_FS_EXFAT;
    if (memcmp(sec + 3, "NTFS    ", 8) == 0 &&
        sec[510] == 0x55 && sec[511] == 0xAA)
        return DISK_FS_NTFS;
    // FAT32's OEM name is arbitrary (many ESPs use "MSDOS5.0"), so detect
    // it from BPB geometry instead of requiring the literal "FAT32   ".
    uint16_t fat_bps = (uint16_t)sec[11] | ((uint16_t)sec[12] << 8);
    uint16_t fat_reserved = (uint16_t)sec[14] | ((uint16_t)sec[15] << 8);
    uint16_t fat_root_entries = (uint16_t)sec[17] | ((uint16_t)sec[18] << 8);
    uint32_t fat_size32 = (uint32_t)sec[36] | ((uint32_t)sec[37] << 8) |
                          ((uint32_t)sec[38] << 16) | ((uint32_t)sec[39] << 24);
    if (fat_bps == 512 && sec[13] && !(sec[13] & (sec[13] - 1)) &&
        fat_reserved && sec[16] >= 1 && fat_root_entries == 0 && fat_size32 &&
        sec[510] == 0x55 && sec[511] == 0xAA)
        return DISK_FS_FAT32;
    // Il superblock ext4 comincia a 1024 byte dall'inizio del volume;
    // il magic 0xEF53 si trova a offset 56.
    if (count > 2 && ata_read_sectors_on(drive, start + 2, 1, sec) &&
        sec[56] == 0x53 && sec[57] == 0xEF)
        return DISK_FS_EXT4;
    return DISK_FS_UNKNOWN;
}

static bool guid_is_zero(const uint8_t *guid)
{
    for (int i = 0; i < 16; ++i)
        if (guid[i]) return false;
    return true;
}

static int disk_gpt_partitions(int index, const ata_drive_t *d,
                               disk_partition_t *out, int capacity)
{
    uint8_t hdr[512];
    if (!d || d->sectors < 2 ||
        !ata_read_sectors_on(index, 1, 1, hdr) ||
        memcmp(hdr, "EFI PART", 8) != 0)
        return 0;
    uint32_t header_size = 0, entry_count = 0, entry_size = 0;
    uint64_t entries_lba = 0;
    memcpy(&header_size, hdr + 12, 4);
    memcpy(&entries_lba, hdr + 72, 8);
    memcpy(&entry_count, hdr + 80, 4);
    memcpy(&entry_size, hdr + 84, 4);
    if (header_size < 92 || header_size > 512 || !entry_count ||
        entry_size != 128 || entries_lba >= d->sectors)
        return 0;
    if (entry_count > DISK_MAX_PARTITIONS) entry_count = DISK_MAX_PARTITIONS;

    int found = 0;
    uint8_t sec[512];
    uint64_t cached_lba = UINT64_MAX;
    for (uint32_t n = 0; n < entry_count && found < capacity; ++n)
    {
        uint64_t byte_off = (uint64_t)n * entry_size;
        uint64_t lba = entries_lba + byte_off / 512;
        uint32_t off = (uint32_t)(byte_off % 512);
        if (lba >= d->sectors || off + 128 > 512) break;
        if (lba != cached_lba)
        {
            if (!ata_read_sectors_on(index, lba, 1, sec)) break;
            cached_lba = lba;
        }
        const uint8_t *e = sec + off;
        if (guid_is_zero(e)) continue;
        uint64_t first = 0, last = 0;
        memcpy(&first, e + 32, 8);
        memcpy(&last, e + 40, 8);
        if (!first || last < first || last >= d->sectors) continue;
        disk_partition_t *p = &out[found++];
        memset(p, 0, sizeof(*p));
        p->number = (uint32_t)found;
        p->first_sector = first;
        p->sector_count = last - first + 1;
        p->gpt = true;
        p->filesystem = disk_detect_fs(index, first, p->sector_count);
    }
    return found;
}

static int disk_mbr_partitions(int index, const ata_drive_t *d,
                               disk_partition_t *out, int capacity)
{
    uint8_t mbr[512];
    if (!d || !ata_read_sectors_on(index, 0, 1, mbr) ||
        mbr[510] != 0x55 || mbr[511] != 0xAA)
        return 0;
    uint64_t ext_base = 0, ext_end = 0;
    int found = 0;
    for (int i = 0; i < 4 && found < capacity; ++i)
    {
        const uint8_t *e = mbr + 446 + i * 16;
        uint32_t first = 0, sectors = 0;
        memcpy(&first, e + 8, 4);
        memcpy(&sectors, e + 12, 4);
        if (e[4] == 0x05 || e[4] == 0x0F || e[4] == 0x85)
        {
            if (first && sectors && (uint64_t)first + sectors <= d->sectors)
            {
                ext_base = first;
                ext_end = (uint64_t)first + sectors;
            }
            continue;
        }
        if (!e[4] || e[4] == 0xEE || !first || !sectors ||
            (uint64_t)first + sectors > d->sectors)
            continue;
        disk_partition_t *p = &out[found++];
        memset(p, 0, sizeof(*p));
        p->number = (uint32_t)found;
        p->first_sector = first;
        p->sector_count = sectors;
        p->mbr_type = e[4];
        p->filesystem = disk_detect_fs(index, first, sectors);
    }

    if (!ext_base || !ext_end) return found;
    uint64_t current = ext_base;
    uint64_t visited[32];
    int visits = 0;
    while (current >= ext_base && current < ext_end && visits < 32 &&
           found < capacity)
    {
        bool repeated = false;
        for (int i = 0; i < visits; ++i)
            if (visited[i] == current) { repeated = true; break; }
        if (repeated) break;
        visited[visits++] = current;
        uint8_t ebr[512];
        if (!ata_read_sectors_on(index, current, 1, ebr) ||
            ebr[510] != 0x55 || ebr[511] != 0xAA)
            break;

        const uint8_t *logical = ebr + 446;
        uint32_t rel = 0, sectors = 0;
        memcpy(&rel, logical + 8, 4);
        memcpy(&sectors, logical + 12, 4);
        uint64_t first = current + rel;
        if (logical[4] && logical[4] != 0x05 && logical[4] != 0x0F &&
            logical[4] != 0x85 && rel && sectors && first >= ext_base &&
            first < ext_end && sectors <= ext_end - first &&
            first + sectors <= d->sectors)
        {
            disk_partition_t *p = &out[found++];
            memset(p, 0, sizeof(*p));
            p->number = (uint32_t)found;
            p->first_sector = first;
            p->sector_count = sectors;
            p->mbr_type = logical[4];
            p->logical = true;
            p->filesystem = disk_detect_fs(index, first, sectors);
        }

        const uint8_t *link = ebr + 462;
        uint32_t link_rel = 0, link_size = 0;
        memcpy(&link_rel, link + 8, 4);
        memcpy(&link_size, link + 12, 4);
        if (!link_rel || !link_size ||
            !(link[4] == 0x05 || link[4] == 0x0F || link[4] == 0x85))
            break;
        current = ext_base + link_rel;
    }
    return found;
}

int disk_partition_count(int index)
{
    ata_drive_t *d = ata_get_drive_at(index);
    if (!d || !d->present || d->is_cdrom) return 0;
    uint8_t mbr[512];
    if (!ata_read_sectors_on(index, 0, 1, mbr) ||
        mbr[510] != 0x55 || mbr[511] != 0xAA)
        return 0;
    // Protective MBR: la tabella reale e' GPT.
    for (int i = 0; i < 4; ++i)
        if (mbr[446 + i * 16 + 4] == 0xEE)
        {
            disk_partition_t parts[DISK_MAX_PARTITIONS];
            return disk_gpt_partitions(index, d, parts, DISK_MAX_PARTITIONS);
        }

    disk_partition_t parts[DISK_MAX_PARTITIONS];
    return disk_mbr_partitions(index, d, parts, DISK_MAX_PARTITIONS);
}

bool disk_partition_info(int index, int number, disk_partition_t *out)
{
    ata_drive_t *d = ata_get_drive_at(index);
    if (!out || !d || !d->present || d->is_cdrom || number < 1 ||
        number > DISK_MAX_PARTITIONS)
        return false;
    uint8_t mbr[512];
    if (!ata_read_sectors_on(index, 0, 1, mbr) ||
        mbr[510] != 0x55 || mbr[511] != 0xAA)
        return false;
    for (int i = 0; i < 4; ++i)
        if (mbr[446 + i * 16 + 4] == 0xEE)
        {
            disk_partition_t parts[DISK_MAX_PARTITIONS];
            int n = disk_gpt_partitions(index, d, parts, DISK_MAX_PARTITIONS);
            for (int k = 0; k < n; ++k)
                if ((int)parts[k].number == number) { *out = parts[k]; return true; }
            return false;
        }
    disk_partition_t parts[DISK_MAX_PARTITIONS];
    int count = disk_mbr_partitions(index, d, parts, DISK_MAX_PARTITIONS);
    for (int i = 0; i < count; ++i)
        if ((int)parts[i].number == number) { *out = parts[i]; return true; }
    return false;
}

static void wle32(uint8_t *p, uint32_t v);
static void wle64(uint8_t *p, uint64_t v);

static uint32_t gpt_crc32(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return ~crc;
}

static bool disk_is_protective_mbr(const uint8_t mbr[512])
{
    if (mbr[510] != 0x55 || mbr[511] != 0xAA) return false;
    for (int i = 0; i < 4; ++i)
        if (mbr[446 + i * 16 + 4] == 0xEE) return true;
    return false;
}

static bool disk_gpt_load(int index, const ata_drive_t *d, uint8_t hdr[512],
                          uint8_t **table_out, uint32_t *entry_count_out,
                          uint32_t *entry_size_out, uint64_t *entries_lba_out)
{
    if (!d || d->sectors < 34 || !ata_read_sectors_on(index, 1, 1, hdr) ||
        memcmp(hdr, "EFI PART", 8) != 0)
        return false;
    uint32_t header_size = 0, entry_count = 0, entry_size = 0;
    uint64_t entries_lba = 0;
    memcpy(&header_size, hdr + 12, 4);
    memcpy(&entries_lba, hdr + 72, 8);
    memcpy(&entry_count, hdr + 80, 4);
    memcpy(&entry_size, hdr + 84, 4);
    if (header_size < 92 || header_size > 512 || !entry_count ||
        entry_count > 1024 || entry_size != 128 || entries_lba >= d->sectors)
        return false;
    uint32_t table_bytes = entry_count * entry_size;
    uint32_t table_secs = (table_bytes + 511u) / 512u;
    if (entries_lba + table_secs > d->sectors) return false;

    uint8_t *table = (uint8_t *)malloc(table_secs * 512u);
    if (!table) return false;
    for (uint32_t s = 0; s < table_secs; ++s) {
        if (!ata_read_sectors_on(index, entries_lba + s, 1, table + (size_t)s * 512u)) {
            free(table);
            return false;
        }
    }
    *table_out = table;
    *entry_count_out = entry_count;
    *entry_size_out = entry_size;
    *entries_lba_out = entries_lba;
    return true;
}

static bool disk_gpt_commit(int index, const ata_drive_t *d, uint8_t hdr[512],
                            const uint8_t *table, uint32_t entry_count,
                            uint32_t entry_size, uint64_t entries_lba)
{
    uint32_t header_size = 0;
    memcpy(&header_size, hdr + 12, 4);
    uint32_t table_bytes = entry_count * entry_size;
    uint32_t table_secs = (table_bytes + 511u) / 512u;
    uint32_t entries_crc = gpt_crc32(table, table_bytes);
    wle32(hdr + 88, entries_crc);
    wle32(hdr + 16, 0);
    uint32_t hdr_crc = gpt_crc32(hdr, header_size);
    wle32(hdr + 16, hdr_crc);

    for (uint32_t s = 0; s < table_secs; ++s) {
        if (!ata_write_sectors_on(index, entries_lba + s, 1,
                                  (uint8_t *)(table + (size_t)s * 512u)))
            return false;
    }
    if (!ata_write_sectors_on(index, 1, 1, hdr)) return false;

    uint64_t my_lba = 0, alt_lba = 0;
    memcpy(&my_lba, hdr + 24, 8);
    memcpy(&alt_lba, hdr + 32, 8);
    if (alt_lba > 1 && alt_lba < d->sectors && alt_lba >= table_secs + 1) {
        uint8_t bkp_hdr[512];
        memcpy(bkp_hdr, hdr, 512);
        uint64_t bkp_entries_lba = alt_lba - table_secs;
        wle64(bkp_hdr + 24, alt_lba);
        wle64(bkp_hdr + 32, my_lba);
        wle64(bkp_hdr + 72, bkp_entries_lba);
        wle32(bkp_hdr + 16, 0);
        wle32(bkp_hdr + 16, gpt_crc32(bkp_hdr, header_size));
        for (uint32_t s = 0; s < table_secs; ++s)
            (void)ata_write_sectors_on(index, bkp_entries_lba + s, 1,
                                       (uint8_t *)(table + (size_t)s * 512u));
        (void)ata_write_sectors_on(index, alt_lba, 1, bkp_hdr);
    }
    return true;
}

static bool disk_delete_partition_gpt(int index, const ata_drive_t *d, int number)
{
    uint8_t hdr[512];
    uint8_t *table = NULL;
    uint32_t entry_count = 0, entry_size = 0;
    uint64_t entries_lba = 0;
    if (!disk_gpt_load(index, d, hdr, &table, &entry_count, &entry_size, &entries_lba))
        return false;

    int found = 0;
    int target_idx = -1;
    for (uint32_t n = 0; n < entry_count; ++n) {
        const uint8_t *e = table + (size_t)n * entry_size;
        if (guid_is_zero(e)) continue;
        uint64_t first = 0, last = 0;
        memcpy(&first, e + 32, 8);
        memcpy(&last, e + 40, 8);
        if (!first || last < first || last >= d->sectors) continue;
        if (++found == number) { target_idx = (int)n; break; }
    }
    if (target_idx < 0) { free(table); return false; }

    memset(table + (size_t)target_idx * entry_size, 0, entry_size);
    bool ok = disk_gpt_commit(index, d, hdr, table, entry_count, entry_size, entries_lba);
    free(table);
    return ok;
}

static bool disk_create_partition_gpt(int index, const ata_drive_t *d, uint32_t size_mib)
{
    uint8_t hdr[512];
    uint8_t *table = NULL;
    uint32_t entry_count = 0, entry_size = 0;
    uint64_t entries_lba = 0;
    if (!disk_gpt_load(index, d, hdr, &table, &entry_count, &entry_size, &entries_lba))
        return false;

    uint64_t first_usable = 0, last_usable = 0;
    memcpy(&first_usable, hdr + 40, 8);
    memcpy(&last_usable, hdr + 48, 8);
    if (first_usable < 34 || last_usable >= d->sectors || last_usable <= first_usable) {
        free(table);
        return false;
    }

    int free_slot = -1;
    uint64_t occ_start[DISK_MAX_PARTITIONS], occ_end[DISK_MAX_PARTITIONS];
    int occupied = 0;
    for (uint32_t n = 0; n < entry_count; ++n) {
        const uint8_t *e = table + (size_t)n * entry_size;
        if (guid_is_zero(e)) {
            if (free_slot < 0) free_slot = (int)n;
            continue;
        }
        uint64_t f = 0, l = 0;
        memcpy(&f, e + 32, 8);
        memcpy(&l, e + 40, 8);
        if (f && l >= f && occupied < DISK_MAX_PARTITIONS) {
            occ_start[occupied] = f;
            occ_end[occupied] = l + 1;
            occupied++;
        }
    }
    if (free_slot < 0) { free(table); return false; }

    uint64_t need = (uint64_t)size_mib * 2048ull;
    uint64_t candidate = (first_usable < 2048ull) ? 2048ull : ((first_usable + 2047ull) & ~2047ull);
    for (int pass = 0; pass <= occupied + 1; ++pass) {
        int next = -1;
        for (int i = 0; i < occupied; ++i) {
            if (occ_end[i] > candidate && (next < 0 || occ_start[i] < occ_start[next]))
                next = i;
        }
        if (next >= 0 && occ_start[next] <= candidate) {
            candidate = (occ_end[next] + 2047ull) & ~2047ull;
            continue;
        }
        uint64_t limit = (next < 0) ? (last_usable + 1) : occ_start[next];
        if (limit >= candidate && limit - candidate >= need) break;
        if (next < 0) { free(table); return false; }
        candidate = (occ_end[next] + 2047ull) & ~2047ull;
    }
    if (candidate < first_usable || candidate + need - 1 > last_usable) {
        free(table);
        return false;
    }

    static const uint8_t basic_data_guid[16] = {
        0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44,
        0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7
    };
    uint8_t *e = table + (size_t)free_slot * entry_size;
    memset(e, 0, entry_size);
    memcpy(e, basic_data_guid, 16);
    wle64(e + 16, candidate ^ 0x464952454C4F4F4DULL);
    wle64(e + 24, (candidate + need) ^ ((uint64_t)free_slot << 32) ^ d->sectors);
    e[22] = (uint8_t)((e[22] & 0x0Fu) | 0x40u); // UUID v4
    e[24] = (uint8_t)((e[24] & 0x3Fu) | 0x80u);
    wle64(e + 32, candidate);
    wle64(e + 40, candidate + need - 1);
    // Nome UTF-16LE: "FireLoom"
    const char *pname = "FireLoom";
    for (int i = 0; pname[i]; ++i) e[56 + i * 2] = (uint8_t)pname[i];

    bool ok = disk_gpt_commit(index, d, hdr, table, entry_count, entry_size, entries_lba);
    free(table);
    return ok;
}

uint32_t disk_largest_free_mib(int index)
{
    ata_drive_t *d = ata_get_drive_at(index);
    if (!d || !d->present || d->is_cdrom || d->sectors <= 2048) return 0;

    uint8_t mbr[512];
    if (!ata_read_sectors_on(index, 0, 1, mbr)) return 0;

    uint64_t first_usable = 2048;
    uint64_t end_usable = d->sectors;
    uint64_t occ_start[DISK_MAX_PARTITIONS], occ_end[DISK_MAX_PARTITIONS];
    int occupied = 0;

    if (disk_is_protective_mbr(mbr)) {
        uint8_t hdr[512];
        uint8_t *table = NULL;
        uint32_t entry_count = 0, entry_size = 0;
        uint64_t entries_lba = 0;
        if (!disk_gpt_load(index, d, hdr, &table, &entry_count, &entry_size, &entries_lba))
            return 0;
        uint64_t fu = 0, lu = 0;
        memcpy(&fu, hdr + 40, 8);
        memcpy(&lu, hdr + 48, 8);
        if (fu > first_usable) first_usable = (fu + 2047ull) & ~2047ull;
        if (lu + 1 < end_usable) end_usable = lu + 1;
        for (uint32_t n = 0; n < entry_count && occupied < DISK_MAX_PARTITIONS; ++n) {
            const uint8_t *e = table + (size_t)n * entry_size;
            if (guid_is_zero(e)) continue;
            uint64_t f = 0, l = 0;
            memcpy(&f, e + 32, 8);
            memcpy(&l, e + 40, 8);
            if (f && l >= f) { occ_start[occupied] = f; occ_end[occupied] = l + 1; occupied++; }
        }
        free(table);
    } else if (mbr[510] == 0x55 && mbr[511] == 0xAA) {
        if (end_usable > 0xFFFFFFFFull) end_usable = 0xFFFFFFFFull;
        for (int i = 0; i < 4; ++i) {
            const uint8_t *e = mbr + 446 + i * 16;
            if (!e[4]) continue;
            uint32_t f = 0, s = 0;
            memcpy(&f, e + 8, 4);
            memcpy(&s, e + 12, 4);
            if (f && s) { occ_start[occupied] = f; occ_end[occupied] = (uint64_t)f + s; occupied++; }
        }
    }

    uint64_t best = 0;
    uint64_t candidate = first_usable;
    for (int pass = 0; pass <= occupied + 1 && candidate < end_usable; ++pass) {
        int next = -1;
        for (int i = 0; i < occupied; ++i) {
            if (occ_end[i] > candidate && (next < 0 || occ_start[i] < occ_start[next]))
                next = i;
        }
        if (next >= 0 && occ_start[next] <= candidate) {
            candidate = (occ_end[next] + 2047ull) & ~2047ull;
            continue;
        }
        uint64_t limit = (next < 0) ? end_usable : occ_start[next];
        if (limit > candidate) {
            uint64_t gap = limit - candidate;
            if (gap > best) best = gap;
        }
        if (next < 0) break;
        candidate = (occ_end[next] + 2047ull) & ~2047ull;
    }
    uint64_t mib = best / 2048ull;
    return mib > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)mib;
}

bool disk_delete_partition_mbr(int index, int number)
{
    disk_partition_t selected;
    if (number < 1 || !disk_partition_info(index, number, &selected) || selected.logical)
        return false;
    ata_drive_t *d = ata_get_drive_at(index);
    if (!d || !d->present || d->is_cdrom || disk_is_system(index))
        return false;
    uint8_t mbr[512];
    if (!ata_read_sectors_on(index, 0, 1, mbr))
        return false;
    if (disk_is_protective_mbr(mbr))
        return disk_delete_partition_gpt(index, d, number);
    if (number > 4 || mbr[510] != 0x55 || mbr[511] != 0xAA)
        return false;
    int current = 0, slot = -1;
    for (int i = 0; i < 4; ++i)
    {
        uint8_t *e = mbr + 446 + i * 16;
        uint32_t first = 0, sectors = 0;
        memcpy(&first, e + 8, 4);
        memcpy(&sectors, e + 12, 4);
        if (!e[4] || !first || !sectors) continue;
        if (e[4] == 0x05 || e[4] == 0x0F || e[4] == 0x85)
            continue;
        if (++current == number) { slot = i; break; }
    }
    if (slot < 0) return false;
    memset(mbr + 446 + slot * 16, 0, 16);
    if (!ata_write_sectors_on(index, 0, 1, mbr)) return false;
    uint8_t check[512];
    return ata_read_sectors_on(index, 0, 1, check) &&
           memcmp(check, mbr, sizeof(mbr)) == 0;
}

bool disk_create_partition_mbr(int index, uint32_t size_mib)
{
    if (!size_mib || size_mib > 0x7FFFFFFFu) return false;
    uint8_t mbr[512];
    ata_drive_t *d = ata_get_drive_at(index);
    if (!d || !d->present || d->is_cdrom || disk_is_system(index) ||
        !ata_read_sectors_on(index, 0, 1, mbr))
        return false;
    if (disk_is_protective_mbr(mbr))
        return disk_create_partition_gpt(index, d, size_mib);
    bool blank = true;
    for (int i = 0; i < 512; ++i) if (mbr[i]) { blank = false; break; }
    if (blank) { memset(mbr, 0, sizeof(mbr)); mbr[510] = 0x55; mbr[511] = 0xAA; }
    else if (mbr[510] != 0x55 || mbr[511] != 0xAA) return false;

    int slot = -1;
    uint64_t occupied_start[4], occupied_end[4];
    int occupied = 0;
    for (int i = 0; i < 4; ++i)
    {
        uint8_t *e = mbr + 446 + i * 16;
        if (!e[4]) { if (slot < 0) slot = i; continue; }
        if (e[4] == 0xEE || e[4] == 0x05 || e[4] == 0x0F || e[4] == 0x85)
            return false;
        uint32_t first = 0, sectors = 0;
        memcpy(&first, e + 8, 4);
        memcpy(&sectors, e + 12, 4);
        if (!first || !sectors || (uint64_t)first + sectors > d->sectors)
            return false;
        occupied_start[occupied] = first;
        occupied_end[occupied] = (uint64_t)first + sectors;
        ++occupied;
    }
    if (slot < 0) return false;
    uint64_t need = (uint64_t)size_mib * 2048;
    uint64_t candidate = 2048;
    for (int pass = 0; pass <= occupied + 1; ++pass)
    {
        int next = -1;
        for (int i = 0; i < occupied; ++i)
            if (occupied_end[i] > candidate &&
                (next < 0 || occupied_start[i] < occupied_start[next]))
                next = i;
        if (next >= 0 && occupied_start[next] <= candidate)
        {
            candidate = (occupied_end[next] + 2047) & ~2047ull;
            continue;
        }
        uint64_t limit = next < 0 ? d->sectors : occupied_start[next];
        if (limit >= candidate && limit - candidate >= need) break;
        if (next < 0) return false;
        candidate = (occupied_end[next] + 2047) & ~2047ull;
    }
    if (candidate > 0xFFFFFFFFull || need > 0xFFFFFFFFull ||
        candidate + need > d->sectors || candidate + need > 0x100000000ull)
        return false;
    uint8_t *e = mbr + 446 + slot * 16;
    memset(e, 0, 16);
    e[1] = 0xFE; e[2] = 0xFF; e[3] = 0xFF;
    e[4] = 0x07; // Microsoft basic data / exFAT
    e[5] = 0xFE; e[6] = 0xFF; e[7] = 0xFF;
    wle32(e + 8, (uint32_t)candidate);
    wle32(e + 12, (uint32_t)need);
    if (!ata_write_sectors_on(index, 0, 1, mbr)) return false;
    uint8_t check[512];
    return ata_read_sectors_on(index, 0, 1, check) &&
           memcmp(check, mbr, sizeof(mbr)) == 0;
}

// ─── scrittura little-endian ────────────────────────────────────────────────
static void wle16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wle32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void wle64(uint8_t *p, uint64_t v)
{
    wle32(p, (uint32_t)v);
    wle32(p + 4, (uint32_t)(v >> 32));
}

// ─── upcase table ───────────────────────────────────────────────────────────
// Maiuscola per la compressione tabella (Latin/Greco/Cirillico + singoli).
static uint16_t up_char(uint32_t c)
{
    if (c >= 'a' && c <= 'z') return (uint16_t)(c - 32);
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return (uint16_t)(c - 32);
    if (c == 0xFF) return 0x178;
    if (c == 0xB5) return 0x39C;
    if (c == 0x131) return 0x130;
    if (c >= 0x100 && c <= 0x12F && (c & 1)) return (uint16_t)(c - 1);
    if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) return (uint16_t)(c - 32);
    if (c == 0x3C2) return 0x3A3;
    if (c >= 0x430 && c <= 0x44F) return (uint16_t)(c - 32);
    if (c >= 0x450 && c <= 0x45F && (c & 1)) return (uint16_t)(c - 1);
    return (uint16_t)c;
}

// Scrive la tabella compressa (0xFFFF = run di identita') in out, ritorna byte.
// out deve poter contenere 131076 byte (caso peggiore).
static size_t upcase_build(uint8_t *out)
{
    size_t pos = 0;
    uint32_t run = 0;
    for (uint32_t c = 0; c < 0x10000; c++)
    {
        if (up_char(c) == c)
        {
            run++;
            continue;
        }
        if (run)
        {
            // Scarica il run a pezzi da max 0xFFFE (0xFFFF riservato come escape).
            while (run)
            {
                uint32_t chunk = run > 0xFFFE ? 0xFFFE : run;
                wle16(out + pos, 0xFFFF); pos += 2;
                wle16(out + pos, (uint16_t)chunk); pos += 2;
                run -= chunk;
            }
        }
        wle16(out + pos, up_char(c)); pos += 2;
    }
    while (run)
    {
        uint32_t chunk = run > 0xFFFE ? 0xFFFE : run;
        wle16(out + pos, 0xFFFF); pos += 2;
        wle16(out + pos, (uint16_t)chunk); pos += 2;
        run -= chunk;
    }
    return pos;
}

// Checksum 32 bit della tabella upcase (rotate-right + somma per byte).
static uint32_t upcase_checksum(const uint8_t *tab, size_t len)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < len; i++)
    {
        if (sum & 1) sum = (sum >> 1) | 0x80000000u;
        else         sum = (sum >> 1);
        sum = (sum + tab[i]) & 0xFFFFFFFFu;
    }
    return sum;
}

// Codice boot MBR di GRUB i386-pc (primi 440 byte di boot.img).
// Carica core.img da LBA1 a 0x8000. Verificato con QEMU.
static const uint8_t grub_mbr_code[440] = {
    0xeb, 0x63, 0x90, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xff, 0xfa, 0xeb, 0x05, 0xf6, 0xc2, 0x80, 0x74,
    0x05, 0xf6, 0xc2, 0x70, 0x74, 0x02, 0xb2, 0x80, 0xea, 0x79, 0x7c, 0x00,
    0x00, 0x31, 0xc0, 0x8e, 0xd8, 0x8e, 0xd0, 0xbc, 0x00, 0x20, 0xfb, 0xa0,
    0x64, 0x7c, 0x3c, 0xff, 0x74, 0x02, 0x88, 0xc2, 0x52, 0xbb, 0x17, 0x04,
    0xf6, 0x07, 0x03, 0x74, 0x06, 0xbe, 0x88, 0x7d, 0xe8, 0x17, 0x01, 0xbe,
    0x05, 0x7c, 0xb4, 0x41, 0xbb, 0xaa, 0x55, 0xcd, 0x13, 0x5a, 0x52, 0x72,
    0x3d, 0x81, 0xfb, 0x55, 0xaa, 0x75, 0x37, 0x83, 0xe1, 0x01, 0x74, 0x32,
    0x31, 0xc0, 0x89, 0x44, 0x04, 0x40, 0x88, 0x44, 0xff, 0x89, 0x44, 0x02,
    0xc7, 0x04, 0x10, 0x00, 0x66, 0x8b, 0x1e, 0x5c, 0x7c, 0x66, 0x89, 0x5c,
    0x08, 0x66, 0x8b, 0x1e, 0x60, 0x7c, 0x66, 0x89, 0x5c, 0x0c, 0xc7, 0x44,
    0x06, 0x00, 0x70, 0xb4, 0x42, 0xcd, 0x13, 0x72, 0x05, 0xbb, 0x00, 0x70,
    0xeb, 0x76, 0xb4, 0x08, 0xcd, 0x13, 0x73, 0x0d, 0x5a, 0x84, 0xd2, 0x0f,
    0x83, 0xd0, 0x00, 0xbe, 0x93, 0x7d, 0xe9, 0x82, 0x00, 0x66, 0x0f, 0xb6,
    0xc6, 0x88, 0x64, 0xff, 0x40, 0x66, 0x89, 0x44, 0x04, 0x0f, 0xb6, 0xd1,
    0xc1, 0xe2, 0x02, 0x88, 0xe8, 0x88, 0xf4, 0x40, 0x89, 0x44, 0x08, 0x0f,
    0xb6, 0xc2, 0xc0, 0xe8, 0x02, 0x66, 0x89, 0x04, 0x66, 0xa1, 0x60, 0x7c,
    0x66, 0x09, 0xc0, 0x75, 0x4e, 0x66, 0xa1, 0x5c, 0x7c, 0x66, 0x31, 0xd2,
    0x66, 0xf7, 0x34, 0x88, 0xd1, 0x31, 0xd2, 0x66, 0xf7, 0x74, 0x04, 0x3b,
    0x44, 0x08, 0x7d, 0x37, 0xfe, 0xc1, 0x88, 0xc5, 0x30, 0xc0, 0xc1, 0xe8,
    0x02, 0x08, 0xc1, 0x88, 0xd0, 0x5a, 0x88, 0xc6, 0xbb, 0x00, 0x70, 0x8e,
    0xc3, 0x31, 0xdb, 0xb8, 0x01, 0x02, 0xcd, 0x13, 0x72, 0x1e, 0x8c, 0xc3,
    0x60, 0x1e, 0xb9, 0x00, 0x01, 0x8e, 0xdb, 0x31, 0xf6, 0xbf, 0x00, 0x80,
    0x8e, 0xc6, 0xfc, 0xf3, 0xa5, 0x1f, 0x61, 0xff, 0x26, 0x5a, 0x7c, 0xbe,
    0x8e, 0x7d, 0xeb, 0x03, 0xbe, 0x9d, 0x7d, 0xe8, 0x34, 0x00, 0xbe, 0xa2,
    0x7d, 0xe8, 0x2e, 0x00, 0xcd, 0x18, 0xeb, 0xfe, 0x47, 0x52, 0x55, 0x42,
    0x20, 0x00, 0x47, 0x65, 0x6f, 0x6d, 0x00, 0x48, 0x61, 0x72, 0x64, 0x20,
    0x44, 0x69, 0x73, 0x6b, 0x00, 0x52, 0x65, 0x61, 0x64, 0x00, 0x20, 0x45,
    0x72, 0x72, 0x6f, 0x72, 0x0d, 0x0a, 0x00, 0xbb, 0x01, 0x00, 0xb4, 0x0e,
    0xcd, 0x10, 0xac, 0x3c, 0x00, 0x75, 0xf4, 0xc3,
};

// ─── format ─────────────────────────────────────────────────────────────────
// Layout avviabile: MBR a LBA0 (codice GRUB + 1 partizione 07) + gap LBA1..2047
// per core.img + exFAT dentro la partizione (base 2048).
#define BOOT_PART_BASE 2048ull
static bool disk_format_exfat_range(int index, const char *label,
                                    uint64_t P, uint64_t SV,
                                    bool write_boot_mbr)
{
    ata_drive_t *d = ata_get_drive_at(index);
    if (!d || !d->present || d->is_cdrom) return false;
    if (write_boot_mbr && disk_is_system(index)) return false;
    if (!label || !label[0]) return false;

    if (P >= d->sectors || SV < 8192 || SV > d->sectors - P)
        return false;

    // Label: max 11 char ASCII semplici.
    char lab[12];
    int li = 0;
    for (int i = 0; label[i] && li < 11; i++)
    {
        char c = label[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-')
            lab[li++] = c;
    }
    if (!li) return false;
    lab[li] = '\0';

    // Cluster size per dimensione (della partizione).
    uint8_t spc_shift = (SV <= 524288) ? 3 : (SV <= 8388608) ? 6 : 8;
    uint32_t spc = 1u << spc_shift;
    uint32_t cl_size = 512 * spc;

    // FAT + heap (heap allineato a 4KB), RELATIVI all'inizio partizione.
    // La FAT parte al settore 24 del volume, DOPO boot region main+backup
    // (0..23), come fa mkfs.exfat.
    uint64_t fat_len = 8;
    uint64_t heap_off = 24 + fat_len;
    heap_off = (heap_off + 7) & ~7ull;
    uint64_t heap_sectors = (SV > heap_off) ? SV - heap_off : 0;
    uint32_t C = (uint32_t)(heap_sectors >> spc_shift);
    if (C < 16) return false;
    fat_len = ((uint64_t)C * 4 + 511) / 512;
    heap_off = (24 + fat_len + 7) & ~7ull;
    heap_sectors = (SV > heap_off) ? SV - heap_off : 0;
    C = (uint32_t)(heap_sectors >> spc_shift);
    if (C < 16) return false;

    // Allocazione cluster metadata in sequenza dal 2.
    uint32_t bmp_bytes = (C + 7) / 8;
    uint32_t bmp_clusters = (bmp_bytes + cl_size - 1) / cl_size;

    uint8_t *uptab = (uint8_t *)malloc(131076);
    if (!uptab) return false;
    size_t up_len = upcase_build(uptab);
    uint32_t up_clusters = (uint32_t)((up_len + cl_size - 1) / cl_size);

    uint32_t cl_bmp = 2;
    uint32_t cl_up = cl_bmp + bmp_clusters;
    uint32_t cl_root = cl_up + up_clusters;
    uint32_t used_meta = (cl_root + 1) - 2; // cluster 2..cl_root
    if (cl_root + 1 > C + 2) { free(uptab); return false; }

    uint8_t sec[512];

    // --- FAT ---
    {
        uint8_t *fat = (uint8_t *)malloc((size_t)fat_len * 512);
        if (!fat) { free(uptab); return false; }
        memset(fat, 0, (size_t)fat_len * 512);
        wle32(fat + 0, 0xFFFFFFF8u);
        wle32(fat + 4, 0xFFFFFFFFu);
        // Catene: bitmap [cl_bmp .. cl_bmp+bmp_clusters), upcase, root singolo.
        for (uint32_t k = 0; k < bmp_clusters; k++)
        {
            uint32_t c = cl_bmp + k;
            uint32_t nxt = (k + 1 < bmp_clusters) ? c + 1 : 0xFFFFFFFFu;
            wle32(fat + (size_t)c * 4, nxt);
        }
        for (uint32_t k = 0; k < up_clusters; k++)
        {
            uint32_t c = cl_up + k;
            uint32_t nxt = (k + 1 < up_clusters) ? c + 1 : 0xFFFFFFFFu;
            wle32(fat + (size_t)c * 4, nxt);
        }
        wle32(fat + (size_t)cl_root * 4, 0xFFFFFFFFu);
        for (uint64_t s = 0; s < fat_len; s++)
            if (!ata_write_sectors_on(index, P + 24 + s, 1, fat + s * 512))
            {
                free(fat); free(uptab); return false;
            }
        free(fat);
    }

    // --- Bitmap (cluster cl_bmp...) ---
    {
        uint8_t *bmp = (uint8_t *)malloc(bmp_bytes);
        if (!bmp) { free(uptab); return false; }
        memset(bmp, 0, bmp_bytes);
        for (uint32_t c = 2; c < cl_root + 1; c++)
        {
            uint32_t bit = c - 2;
            bmp[bit / 8] |= (uint8_t)(1u << (bit % 8));
        }
        uint8_t *blk = (uint8_t *)malloc(cl_size);
        if (!blk) { free(bmp); free(uptab); return false; }
        size_t off = 0;
        for (uint32_t k = 0; k < bmp_clusters; k++)
        {
            memset(blk, 0, cl_size);
            size_t chunk = bmp_bytes - off > cl_size ? cl_size : bmp_bytes - off;
            memcpy(blk, bmp + off, chunk);
            off += chunk;
            uint32_t lba = (uint32_t)(heap_off + (uint64_t)(cl_bmp + k - 2) * spc);
            for (uint32_t s = 0; s < spc; s++)
                if (!ata_write_sectors_on(index, P + lba + s, 1, blk + (size_t)s * 512))
                {
                    free(blk); free(bmp); free(uptab); return false;
                }
        }
        free(blk); free(bmp);
    }

    // --- Upcase (cluster cl_up...) ---
    {
        uint8_t *blk = (uint8_t *)malloc(cl_size);
        if (!blk) { free(uptab); return false; }
        size_t off = 0;
        for (uint32_t k = 0; k < up_clusters; k++)
        {
            memset(blk, 0, cl_size);
            size_t chunk = up_len - off > cl_size ? cl_size : up_len - off;
            memcpy(blk, uptab + off, chunk);
            off += chunk;
            uint32_t lba = (uint32_t)(heap_off + (uint64_t)(cl_up + k - 2) * spc);
            for (uint32_t s = 0; s < spc; s++)
                if (!ata_write_sectors_on(index, P + lba + s, 1, blk + (size_t)s * 512))
                {
                    free(blk); free(uptab); return false;
                }
        }
        free(blk);
    }
    uint32_t up_csum = upcase_checksum(uptab, up_len);
    free(uptab);

    // --- Root dir (cluster cl_root, azzerato + entry) ---
    {
        uint8_t *blk = (uint8_t *)malloc(cl_size);
        if (!blk) return false;
        memset(blk, 0, cl_size);
        uint8_t *e = blk;
        // 0x81 bitmap
        e[0] = 0x81; e[1] = 0x00;
        wle32(e + 20, cl_bmp);
        wle64(e + 24, bmp_bytes);
        e += 32;
        // 0x82 upcase
        e[0] = 0x82; e[1] = 0x00;
        wle32(e + 4, up_csum);
        wle32(e + 20, cl_up);
        wle64(e + 8, up_len);
        wle64(e + 24, up_len);
        e += 32;
        // 0x83 label
        e[0] = 0x83; e[1] = (uint8_t)li;
        for (int k = 0; k < li; k++)
        {
            e[2 + k * 2] = (uint8_t)lab[k];
            e[3 + k * 2] = 0;
        }
        e += 32;
        // 0x00 end (blk gia' zero)
        uint32_t lba = (uint32_t)(heap_off + (uint64_t)(cl_root - 2) * spc);
        for (uint32_t s = 0; s < spc; s++)
            if (!ata_write_sectors_on(index, P + lba + s, 1,
                                      blk + (size_t)s * 512))
            {
                free(blk); return false;
            }
        free(blk);
    }

    // --- Boot region (settori 0..23: main 0..11 + backup 12..23) ---
    // Linux verifica il checksum sui settori 0..10 (skip 106/107/112).
    {
        memset(sec, 0, 512);
        sec[0] = 0xEB; sec[1] = 0x76; sec[2] = 0x90;
        memcpy(sec + 3, "EXFAT   ", 8);
        wle64(sec + 64, P);              // partition_offset
        wle64(sec + 72, SV);             // volume_length
        wle32(sec + 80, 24);             // fat_offset (dopo boot+backup)
        wle32(sec + 84, (uint32_t)fat_len);
        wle32(sec + 88, (uint32_t)heap_off);
        wle32(sec + 92, C);              // cluster_count
        wle32(sec + 96, cl_root);        // root_dir_cluster
        wle32(sec + 100, 0x12345678u);   // volume_serial
        wle16(sec + 104, 0x0100);        // fs_version
        wle16(sec + 106, 0x0000);        // volume_flags
        sec[108] = 9;                    // bytes_per_sector_shift (512)
        sec[109] = spc_shift;            // sectors_per_cluster_shift
        sec[110] = 1;                    // num_fats
        sec[111] = 0x80;                 // drive_select
        sec[112] = (uint8_t)(used_meta * 100 / (C ? C : 1)); // percent_in_use
        sec[510] = 0x55; sec[511] = 0xAA;

        // Settori 1..10 a zero (estesi), con firma 55AA in coda al settore 8
        // come fa mkfs.exfat; settore 11 = checksum ripetuto; backup 12..23.
        uint8_t *region = (uint8_t *)malloc(24 * 512);
        if (!region) return false;
        memset(region, 0, 24 * 512);
        memcpy(region, sec, 512);
        region[8 * 512 + 508] = 0x00;
        region[8 * 512 + 509] = 0x00;
        region[8 * 512 + 510] = 0x55;
        region[8 * 512 + 511] = 0xAA;
        uint32_t csum = 0;
        for (int i = 0; i < 11 * 512; i++)
        {
            if (i == 106 || i == 107 || i == 112) continue;
            uint8_t b = region[i];
            if (csum & 1) csum = (csum >> 1) | 0x80000000u;
            else          csum = (csum >> 1);
            csum = (csum + b) & 0xFFFFFFFFu;
        }
        for (int k = 0; k < 128; k++)
            wle32(region + 11 * 512 + k * 4, csum);
        memcpy(region + 12 * 512, region, 12 * 512);
        bool okw = true;
        for (int s = 0; s < 24 && okw; s++)
            if (!ata_write_sectors_on(index, P + (uint64_t)s, 1, region + (size_t)s * 512))
                okw = false;
        free(region);
        if (!okw) return false;
    }

    // L'installazione legacy crea il layout avviabile; la formattazione di
    // una partizione esistente non deve toccare tabella o settori vicini.
    if (write_boot_mbr)
    {
        uint8_t mbr[512];
        memset(mbr, 0, 512);
        memcpy(mbr, grub_mbr_code, sizeof(grub_mbr_code));
        // Firma disco non-zero.
        mbr[440] = 0xA1; mbr[441] = 0x1C; mbr[442] = 0xE5; mbr[443] = 0x00;
        // Entry 0: bootable, tipo 07, start=2048, count=SV.
        uint8_t *e = mbr + 446;
        e[0] = 0x80;
        e[1] = 0x20; e[2] = 0x21; e[3] = 0x00; // CHS inizio (plausibile)
        e[4] = 0x07;
        e[5] = 0xFE; e[6] = 0xFF; e[7] = 0xFF; // CHS fine (max)
        wle32(e + 8, (uint32_t)P);
        uint64_t cnt = SV;
        if (cnt > 0xFFFFFFFFull) cnt = 0xFFFFFFFFull;
        wle32(e + 12, (uint32_t)cnt);
        mbr[510] = 0x55; mbr[511] = 0xAA;
        if (!ata_write_sectors_on(index, 0, 1, mbr)) return false;
    }
    return true;
}

bool disk_format(int index, const char *label)
{
    ata_drive_t *d = ata_get_drive_at(index);
    if (!d || !d->present || d->sectors <= BOOT_PART_BASE) return false;
    // The whole-disk path requires LBA 0 to be entirely zero. A failed or
    // unsupported partition-table read must never be treated as empty.
    disk_probe_t probe;
    if (!disk_probe(index, &probe) || !probe.present ||
        probe.kind != DISK_EMPTY)
        return false;
    return disk_format_exfat_range(index, label, BOOT_PART_BASE,
                                   d->sectors - BOOT_PART_BASE, true);
}

bool disk_format_partition_exfat(int index, int number, const char *label)
{
    disk_partition_t p;
    if (disk_is_system_partition(index, number) ||
        !disk_partition_info(index, number, &p) || !label || !label[0])
        return false;
    uint64_t p_end = p.first_sector + p.sector_count;
    if (p_end < p.first_sector) return false;
    int count = disk_partition_count(index);
    for (int n = 1; n <= count; ++n)
    {
        if (n == number) continue;
        disk_partition_t other;
        if (!disk_partition_info(index, n, &other)) return false;
        uint64_t other_end = other.first_sector + other.sector_count;
        if (other_end < other.first_sector ||
            (p.first_sector < other_end && other.first_sector < p_end))
            return false;
    }
    return disk_format_exfat_range(index, label, p.first_sector,
                                   p.sector_count, false);
}

// ─── install_tree ───────────────────────────────────────────────────────────
// Crea l'albero + config + copia *.py. Idempotente (salta cio' che esiste).
// Verboso: mostra mkdir/write/copy come un `cp -v`, piu' riepilogo finale.
// Diagnostica: inst_step ricorda l'ultima fase (disk_install_error la espone
// a Python cosi' la pagina di errore mostra DOVE si e' piantato).
static int inst_dirs = 0, inst_files = 0;
static char inst_step[80] = "";

static void set_step(const char *s)
{
    int i = 0;
    if (!s) s = "";
    while (s[i] && i < (int)sizeof(inst_step) - 1)
    {
        inst_step[i] = s[i];
        i++;
    }
    inst_step[i] = '\0';
}

const char *disk_install_error(void)
{
    return inst_step;
}

static void print_u64(uint64_t v)
{
    char tmp[24];
    int i = 0;
    if (v == 0) { print_char('0'); return; }
    while (v && i < 23) { tmp[i++] = (char)('0' + v % 10); v /= 10; }
    while (i--) print_char(tmp[i]);
}

static bool ensure_dir(exfat_mount_t *m, uint32_t parent, const char *name)
{
    exfat_file_info_t f;
    if (exfat_find_in(m, parent, name, &f))
        return f.is_directory;
    if (!exfat_create_dir_in(m, parent, name))
        return false;
    print_str("mkdir "); print_str(name); print_str("\n");
    inst_dirs++;
    return true;
}

static bool write_text(exfat_mount_t *m, uint32_t parent, const char *name,
                       const char *text)
{
    exfat_file_info_t f;
    if (exfat_find_in(m, parent, name, &f))
        return true; // gia' presente: non sovrascrivere l'utente
    size_t len = strlen(text);
    if (!len) return true;
    if (!exfat_write_file_in(m, parent, name,
                             (const uint8_t *)text, (uint32_t)len))
        return false;
    print_str("write "); print_str(name);
    print_str(" ("); print_u64(len); print_str(" B)\n");
    inst_files++;
    return true;
}

static bool valid_username(const char *u)
{
    if (!u || !u[0]) return false;
    int n = 0;
    while (u[n] && n < 16)
    {
        char c = u[n];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-'))
            return false;
        n++;
    }
    return n > 0 && n <= 15 && u[n] == '\0';
}

// ─── DOOM preinstallato (solo sistema installato) ───────────────────────────
// Crea program/doom/ con il launcher doom.py e copia doom1.wad dal disco
// live (root) se presente. Senza WAD il gioco avvisa all'avvio: la cartella
// e la voce menu esistono comunque solo sul disco installato.
static const char doom_launcher_py[] =
    "\"\"\"DOOM per FireLoom (solo sistema installato: program/doom/).\"\"\"\n"
    "import flwm\n"
    "import fireloom as disp\n"
    "\n"
    "WADS = (\"/program/doom/doom1.wad\", \"program/doom/doom1.wad\",\n"
    "        \"programs/doom/doom1.wad\", \"doom1.wad\")\n"
    "W = 640\n"
    "H = 400\n"
    "\n"
    "\n"
    "def find_wad():\n"
    "    for p in WADS:\n"
    "        try:\n"
    "            if disp.filesize(p) is not None:\n"
    "                return p\n"
    "        except Exception:\n"
    "            pass\n"
    "    return None\n"
    "\n"
    "\n"
    "def main():\n"
    "    try:\n"
    "        flwm.close(win)\n"
    "    except Exception:\n"
    "        pass\n"
    "    wad = find_wad()\n"
    "    if not wad:\n"
    "        flwm.alert(\"DOOM\", \"Manca doom1.wad in program/doom/\")\n"
    "        return\n"
    "    w = flwm.create(\"DOOM\", W + 4, H + 26)\n"
    "    state = {\"run\": False}\n"
    "\n"
    "    def draw(ww):\n"
    "        if state[\"run\"]:\n"
    "            disp.doom_tick(ww.x + 2, ww.y + 24, ww.w - 4, ww.h - 26)\n"
    "        else:\n"
    "            flwm.text(ww, 200, 190,\n"
    "                      \"Caricamento DOOM...\", \"white\")\n"
    "\n"
    "    w.on_draw = draw\n"
    "    w.overlay = True\n"
    "    def throttled(ww):\n"
    "        if state[\"run\"]:\n"
    "            disp.doom_present(ww.x + 2, ww.y + 24, ww.w - 4, ww.h - 26)\n"
    "    w.on_throttled = throttled\n"
    "    flwm.redraw()\n"
    "    try:\n"
    "        ok = disp.doom_start(wad)\n"
    "    except Exception:\n"
    "        ok = False\n"
    "    if not ok:\n"
    "        err = \"?\"\n"
    "        try:\n"
    "            err = disp.doom_error()\n"
    "        except Exception:\n"
    "            pass\n"
    "        flwm.close(w)\n"
    "        flwm.alert(\"DOOM\", \"Avvio fallito: \" + str(err))\n"
    "        return\n"
    "    state[\"run\"] = True\n"
    "    start = disp.ticks_ms()\n"
    "    frame = 1\n"
    "    try:\n"
    "        while disp.doom_running():\n"
    "            present = False\n"
    "            try:\n"
    "                for ww in flwm.windows():\n"
    "                    if ww is w:\n"
    "                        present = True\n"
    "                        break\n"
    "            except Exception:\n"
    "                break\n"
    "            if not present or not w.visible:\n"
    "                break\n"
    "            disp.idle()\n"
    "            flwm.update()\n"
    "            flwm.redraw()\n"
    "            frame += 1\n"
    "            nxt = start + frame * 1000 // 60\n"
    "            while disp.ticks_ms() < nxt:\n"
    "                disp.idle()\n"
    "    finally:\n"
    "        try:\n"
    "            disp.doom_stop()\n"
    "        except Exception:\n"
    "            pass\n"
    "        try:\n"
    "            flwm.close(w)\n"
    "        except Exception:\n"
    "            pass\n"
    "\n"
    "\n"
    "main()\n";

static bool install_doom(exfat_mount_t *m, uint32_t root)
{
    exfat_file_info_t fi;
    uint32_t c_prog = root, c_doom = root;
    if (!ensure_dir(m, root, "program")) return false;
    if (!exfat_find_in(m, root, "program", &fi) || !fi.is_directory)
        return false;
    c_prog = fi.first_cluster;
    if (!ensure_dir(m, c_prog, "doom")) return false;
    if (!exfat_find_in(m, c_prog, "doom", &fi) || !fi.is_directory)
        return false;
    c_doom = fi.first_cluster;
    // doom.py e' nostro: sovrascrivi sempre (gli update del sistema
    // devono arrivare, non e' un file utente).
    {
        exfat_file_info_t old;
        if (exfat_find_in(m, c_doom, "doom.py", &old) && !old.is_directory)
            exfat_delete_file_in(m, c_doom, "doom.py");
    }
    if (!write_text(m, c_doom, "doom.py", doom_launcher_py)) return false;
    // WAD in program/doom/: 1) gia' presente -> tieni, 2) blob incorporato
    // nella ISO (doom/doom1.wad al build) -> scrivi, 3) copia dal live.
    {
        exfat_file_info_t have;
        if (exfat_find_in(m, c_doom, "doom1.wad", &have) && !have.is_directory)
            print_str("doom1.wad gia' presente: tengo.\n");
        else
        {
            extern const uint8_t _binary_doom_doom1_wad_start[] __attribute__((weak));
            extern const uint8_t _binary_doom_doom1_wad_end[] __attribute__((weak));
            size_t wsz = 0;
            if (_binary_doom_doom1_wad_start && _binary_doom_doom1_wad_end &&
                (uintptr_t)_binary_doom_doom1_wad_end >
                (uintptr_t)_binary_doom_doom1_wad_start)
                wsz = (size_t)(_binary_doom_doom1_wad_end -
                               _binary_doom_doom1_wad_start);
            if (wsz > 1024 && wsz <= 64u * 1024u * 1024u)
            {
                if (!exfat_write_file_in(m, c_doom, "doom1.wad",
                                         _binary_doom_doom1_wad_start,
                                         (uint32_t)wsz))
                    return false;
                print_str("write doom1.wad -> program/doom/ (blob, ");
                print_u64((uint64_t)wsz);
                print_str(" B)\n");
                inst_files++;
            }
            else if (exfat_available && global_exfat.mounted)
            {
                exfat_file_info_t wf;
                if (exfat_find_in(&global_exfat,
                                  global_exfat.boot.root_dir_cluster,
                                  "doom1.wad", &wf) &&
                    !wf.is_directory && wf.size > 1024 &&
                    wf.size <= 64u * 1024u * 1024u)
                {
                    uint8_t *wbuf = (uint8_t *)malloc((size_t)wf.size);
                    if (!wbuf) return false;
                    int wrd = exfat_read_file(&global_exfat, &wf, wbuf,
                                              (uint32_t)wf.size);
                    bool wok = (wrd > 0) &&
                        exfat_write_file_in(m, c_doom, "doom1.wad",
                                            wbuf, (uint32_t)wrd);
                    free(wbuf);
                    if (!wok) return false;
                    print_str("copy doom1.wad -> program/doom/ (live, ");
                    print_u64((uint64_t)wrd);
                    print_str(" B)\n");
                    inst_files++;
                }
                else print_str("doom1.wad assente: solo launcher.\n");
            }
            else print_str("doom1.wad assente: solo launcher.\n");
        }
    }
    return true;
}

void disk_ensure_live_doom(void)
{
    extern bool g_installed_system;
    if (g_installed_system) return; // installato: ci pensa l'installer
    if (!exfat_available || !global_exfat.mounted) return;
    // Tutto presente? Silenzio, niente da fare (controllo veloce).
    uint32_t root = global_exfat.boot.root_dir_cluster;
    exfat_file_info_t e1, e2, e3;
    if (exfat_find_in(&global_exfat, root, "program", &e1) && e1.is_directory &&
        exfat_find_in(&global_exfat, e1.first_cluster, "doom", &e2) && e2.is_directory &&
        exfat_find_in(&global_exfat, e2.first_cluster, "doom.py", &e3) && !e3.is_directory &&
        exfat_find_in(&global_exfat, e2.first_cluster, "doom1.wad", &e3) && !e3.is_directory)
        return;
    // Best effort: riusa lo step installer (blob incorporato o copia live).
    install_doom(&global_exfat, root);
}

static bool disk_install_tree_impl(int index, int part_number,
                                   const char *username, bool install_bootstrap)
{
    if (!valid_username(username)) return false;
    ata_drive_t *d = ata_get_drive_at(index);
    if (!d || !d->present || d->is_cdrom) return false;
    exfat_mount_t m;
    memset(&m, 0, sizeof(m));
    set_step("mount");
    disk_partition_t selected;
    if (!disk_partition_info(index, part_number, &selected) ||
        selected.filesystem != DISK_FS_EXFAT ||
        (install_bootstrap ? disk_is_system(index) :
                             disk_is_system_partition(index, part_number)) ||
        !exfat_mount_at(&m, index, selected.first_sector))
        return false;
    inst_dirs = 0;
    inst_files = 0;
    print_str("Installazione albero su hd");
    print_u64((uint64_t)index);
    print_str("...\n");
    uint32_t root = m.boot.root_dir_cluster;
    bool ok = true;

    // Top-level.
    const char *top[] = { "boot", "system", "programs", "user",
                          "temp", "var", NULL };
    set_step("top-dirs");
    for (int i = 0; top[i] && ok; i++)
        ok = ensure_dir(&m, root, top[i]);

    exfat_file_info_t fi;
    uint32_t c_boot = root, c_system = root;
    uint32_t c_user = root, c_var = root;
    set_step("find-dirs");
    if (ok) ok = exfat_find_in(&m, root, "boot", &fi) && (c_boot = fi.first_cluster, true);
    if (ok) ok = exfat_find_in(&m, root, "system", &fi) && (c_system = fi.first_cluster, true);
    if (ok) ok = exfat_find_in(&m, root, "user", &fi) && (c_user = fi.first_cluster, true);
    if (ok) ok = exfat_find_in(&m, root, "var", &fi) && (c_var = fi.first_cluster, true);
    // system/{lib,drivers,fonts}, var/{log,cache}
    if (ok) set_step("sys-dirs");
    if (ok) ok = ensure_dir(&m, c_system, "lib");
    if (ok) ok = ensure_dir(&m, c_system, "drivers");
    if (ok) ok = ensure_dir(&m, c_system, "fonts");
    if (ok) ok = ensure_dir(&m, c_var, "log");
    if (ok) ok = ensure_dir(&m, c_var, "cache");

    // user/shared + user/<nome>/{documents,desktop}
    uint32_t c_home = c_user;
    if (ok) set_step("user-dirs");
    if (ok) ok = ensure_dir(&m, c_user, "shared");
    if (ok) ok = ensure_dir(&m, c_user, username);
    if (ok) ok = exfat_find_in(&m, c_user, username, &fi) && (c_home = fi.first_cluster, true);
    if (ok) ok = ensure_dir(&m, c_home, "documents");
    if (ok) ok = ensure_dir(&m, c_home, "desktop");

    // Config.
    if (ok) set_step("config");
    if (ok) ok = write_text(&m, c_boot, "boot.conf",
        "timeout=3\ndefault=shell\nresolution=auto\nvolume=FIRELOOM\n");
    // Marcatore sistema installato: nasconde il comando `install`.
    if (ok) ok = write_text(&m, c_boot, "installed", "1\n");
    if (ok)
    {
        char sc[128];
        snprintf(sc, sizeof(sc),
                 "user=%s\nlang=it\nkeyboard=us\ntheme=dark\n", username);
        ok = write_text(&m, c_home, "settings.conf", sc);
    }
    // App di benvenuto sul Desktop del nuovo utente (demo flwm).
    if (ok) set_step("welcome");
    if (ok)
    {
        uint32_t c_desk = c_home;
        if (exfat_find_in(&m, c_home, "desktop", &fi) && fi.is_directory)
            c_desk = fi.first_cluster;
        ok = write_text(&m, c_desk, "welcome.py",
            "\"\"\"Benvenuto su FireLoom (demo flwm).\"\"\"\n"
            "def draw(w):\n"
            "    import flwm\n"
            "    flwm.text(w, 24, 40, \"Benvenuto su FireLoom!\", \"white\")\n"
            "    flwm.text(w, 24, 68, \"Finestra vera: trascinala dalla barra.\", \"#9dd9ff\")\n"
            "    flwm.text(w, 24, 92, \"_ riduci, O ingrandisci, X chiudi.\", \"#c7d0e0\")\n"
            "    flwm.text(w, 24, 116, \"Doppio click sul titolo = zoom.\", \"#c7d0e0\")\n"
            "    flwm.text(w, 24, 140, \"Angolo in basso a destra: ridimensiona.\", \"#c7d0e0\")\n"
            "win.on_draw = draw\n");
    }
    if (ok) set_step("install.log");
    if (ok) ok = write_text(&m, c_var, "install.log",
        "FireLoom installer v1\nskeleton ok\n");

    // boot/grub + grub.cfg (il core GRUB lo cerca via search).
    uint32_t c_grub = c_boot;
    if (ok) set_step("grub");
    if (ok) ok = ensure_dir(&m, c_boot, "grub");
    if (ok) ok = exfat_find_in(&m, c_boot, "grub", &fi) && (c_grub = fi.first_cluster, true);
    if (ok) ok = write_text(&m, c_grub, "grub.cfg",
        "set timeout=3\nset default=0\n\nmenuentry \"FireLoom\" {\n    set gfxpayload=keep\n    multiboot2 /boot/kernel.bin\n    boot\n}\n");

    // Kernel in boot/: il blob incorporato nell'ISO è la versione appena
    // compilata. Sovrascrive sempre un eventuale kernel precedente; usare il
    // file già presente sulla destinazione era la causa delle installazioni
    // che sembravano completarsi ma poi avviavano il sistema vecchio.
    if (ok) set_step("kernel.bin");
    // Una destinazione partizione riceve solo i file del sistema. Non
    // scrivere il core GRUB nel gap LBA1 del disco, che non appartiene alla
    // partizione selezionata e puo' sovrascrivere il bootloader dell'utente.
    if (ok)
    {
        extern const uint8_t _binary_targets_x86_64_iso_boot_kernel_bin_start[] __attribute__((weak));
        extern const uint8_t _binary_targets_x86_64_iso_boot_kernel_bin_end[] __attribute__((weak));
        const uint8_t *kb = _binary_targets_x86_64_iso_boot_kernel_bin_start;
        uintptr_t kb_start = (uintptr_t)_binary_targets_x86_64_iso_boot_kernel_bin_start;
        uintptr_t kb_end = (uintptr_t)_binary_targets_x86_64_iso_boot_kernel_bin_end;
        size_t ksz = kb_end > kb_start ? (size_t)(kb_end - kb_start) : 0;
        bool from_blob = (kb_start != 0 && ksz > 1024 &&
                         ksz <= 32u * 1024u * 1024u);
        bool kernel_copied = false;
        if (from_blob)
        {
            kernel_copied = exfat_write_file_in(&m, c_boot, "kernel.bin",
                                                kb, (uint32_t)ksz);
        }
        else if (exfat_available && global_exfat.mounted)
        {
            // Compatibilità per build legacy senza blob: copia dal volume
            // FireLoom attualmente montato, se disponibile.
            exfat_file_info_t kf;
            if (exfat_find_in(&global_exfat, global_exfat.boot.root_dir_cluster,
                              "kernel.bin", &kf) &&
                !kf.is_directory && kf.size > 0 &&
                kf.size <= 32u * 1024u * 1024u)
            {
                uint8_t *kbuf = (uint8_t *)malloc((size_t)kf.size);
                if (kbuf)
                {
                    int krd = exfat_read_file(&global_exfat, &kf, kbuf,
                                              (uint32_t)kf.size);
                    if (krd > 0)
                    {
                        kernel_copied = exfat_write_file_in(
                            &m, c_boot, "kernel.bin", kbuf, (uint32_t)krd);
                    }
                    free(kbuf);
                }
            }
        }
        if (kernel_copied)
        {
            print_str(from_blob ? "kernel aggiornato dall'ISO\n" :
                                  "kernel copiato dal volume FireLoom\n");
        }
        else
        {
            print_str("ERRORE: kernel aggiornato non disponibile; installazione non valida.\n");
            ok = false;
        }
        if (kernel_copied) inst_files++;
    }

    // Scrive core.img grezzo a LBA1.. (gap MBR) per boot senza ISO.
    if (ok) set_step("core.img");
    if (ok && install_bootstrap && exfat_available && global_exfat.mounted)
    {
        exfat_file_info_t cf;
        if (exfat_find_in(&global_exfat, global_exfat.boot.root_dir_cluster,
                          "core.img", &cf) &&
            !cf.is_directory && cf.size > 512 && cf.size <= 2047u * 512u)
        {
            uint32_t nsec = (uint32_t)((cf.size + 511) / 512);
            uint8_t *cbuf = (uint8_t *)malloc((size_t)nsec * 512);
            if (!cbuf) ok = false;
            else
            {
                memset(cbuf, 0, (size_t)nsec * 512);
                int crd = exfat_read_file(&global_exfat, &cf, cbuf,
                                          (uint32_t)cf.size);
                if (crd <= 0) ok = false;
                else
                {
                    for (uint32_t s = 0; s < nsec && ok; s++)
                        if (!ata_write_sectors_on(index, 1 + (uint64_t)s, 1,
                                                  cbuf + (size_t)s * 512))
                            ok = false;
                    if (ok)
                    {
                        print_str("write core.img LBA1.. (");
                        print_u64(nsec);
                        print_str(" settori)\n");
                        inst_files++;
                    }
                }
                free(cbuf);
            }
        }
        else print_str("core.img assente/troppo grande: niente boot MBR.\n");
    }

    // programs/ resta per i NOSTRI programmi (FySearch/FlCompiler) e gli
    // .flz installati: niente piu' copie .py di esempio, niente kernel.bin.
    // shared/ resta come dati condivisi (vuota all'installazione).
    // DOOM (solo installato): program/doom/ con launcher + WAD.
    if (ok) set_step("doom");
    if (ok) ok = install_doom(&m, root);
    exfat_unmount(&m);
    if (ok)
    {
        print_str("Albero ok: ");
        print_u64((uint64_t)inst_dirs);
        print_str(" dir, ");
        print_u64((uint64_t)inst_files);
        print_str(" file.\nRimuovi la ISO e dai reboot per usare il disco.\n");
    }
    else
        print_str("install_tree: FALLITO a meta'.\n");
    return ok;
}

bool disk_install_tree(int index, const char *username)
{
    int count = disk_partition_count(index);
    for (int n = 1; n <= count; ++n)
    {
        disk_partition_t p;
        if (disk_partition_info(index, n, &p) &&
            p.filesystem == DISK_FS_EXFAT)
            return disk_install_tree_impl(index, n, username, true);
    }
    // Compatibilita' con vecchio exFAT superfloppy a LBA0.
    if (disk_partition_count(index) == 0 && exfat_available &&
        global_exfat.mounted && global_exfat.drive == index)
        return false; // superfloppy supporto legacy rimosso per install sicura.
    return false;
}

bool disk_install_tree_partition(int index, int number, const char *username)
{
    return disk_install_tree_impl(index, number, username, false);
}

typedef struct {
    disk_partition_t part;
    uint32_t firmware_part_number;
    uint8_t signature[16];
    uint8_t mbr_type;
    uint8_t signature_type;
} disk_esp_t;

static bool disk_find_esp(int index, int exclude_part, disk_esp_t *out)
{
    static const uint8_t esp_guid[16] = {
        0x28,0x73,0x2A,0xC1,0x1F,0xF8,0xD2,0x11,
        0xBA,0x4B,0x00,0xA0,0xC9,0x3E,0xC9,0x3B
    };
    ata_drive_t *drive = ata_get_drive_at(index);
    if (!drive || !drive->present || !out) return false;
    int count = disk_partition_count(index);
    uint32_t logical_number = 0;
    uint8_t gpt_hdr[512];
    uint64_t gpt_entries_lba = 0;
    uint32_t gpt_entries_count = 0, gpt_entry_size = 0;
    bool have_gpt = ata_read_sectors_on(index, 1, 1, gpt_hdr) &&
                    memcmp(gpt_hdr, "EFI PART", 8) == 0;
    if (have_gpt)
    {
        memcpy(&gpt_entries_lba, gpt_hdr + 72, 8);
        memcpy(&gpt_entries_count, gpt_hdr + 80, 4);
        memcpy(&gpt_entry_size, gpt_hdr + 84, 4);
        if (gpt_entry_size != 128 || !gpt_entries_count ||
            gpt_entries_lba >= drive->sectors)
            have_gpt = false;
        if (gpt_entries_count > DISK_MAX_PARTITIONS)
            gpt_entries_count = DISK_MAX_PARTITIONS;
    }
    uint8_t sec[512];
    uint64_t cached_lba = UINT64_MAX;
    for (uint32_t slot = 0; slot < (have_gpt ? gpt_entries_count : (uint32_t)count); ++slot)
    {
        uint32_t n = slot + 1;
        disk_partition_t p;
        disk_esp_t candidate;
        memset(&candidate, 0, sizeof(candidate));
        candidate.mbr_type = 1;
        candidate.signature_type = 1;
        bool is_esp = false;
        if (have_gpt)
        {
            uint64_t byte_off = (uint64_t)slot * 128;
            uint64_t lba = gpt_entries_lba + byte_off / 512;
            uint32_t off = (uint32_t)(byte_off % 512);
            if (lba >= drive->sectors) break;
            if (lba != cached_lba)
            {
                if (!ata_read_sectors_on(index, lba, 1, sec)) break;
                cached_lba = lba;
            }
            const uint8_t *e = sec + off;
            bool nonzero = false;
            for (int k = 0; k < 16; ++k)
                if (e[k]) { nonzero = true; break; }
            uint64_t first = 0, last = 0;
            memcpy(&first, e + 32, 8);
            memcpy(&last, e + 40, 8);
            if (!nonzero || !first || last < first || last >= drive->sectors)
                continue;
            n = ++logical_number;
            if (!memcmp(e, esp_guid, 16))
            {
                is_esp = true;
                candidate.part.number = n;
                candidate.part.first_sector = first;
                candidate.part.sector_count = last - first + 1;
                candidate.part.gpt = true;
                candidate.part.filesystem = disk_detect_fs(
                    index, first, candidate.part.sector_count);
                memcpy(candidate.signature, e + 16, 16);
                candidate.firmware_part_number = slot + 1;
                candidate.mbr_type = 2;
                candidate.signature_type = 2;
            }
            else
                continue;
        }
        else
        {
            if (!disk_partition_info(index, n, &p)) continue;
            candidate.part = p;
            is_esp = !p.gpt && p.mbr_type == 0xEF;
        }
        if (!is_esp) continue;
        if (n == (uint32_t)exclude_part ||
            candidate.part.filesystem != DISK_FS_FAT32)
            continue;
        if (!have_gpt)
        {
            uint8_t mbr[512];
            if (!ata_read_sectors_on(index, 0, 1, mbr)) return false;
            memcpy(candidate.signature, mbr + 440, 4);
            for (uint32_t slot = 0; slot < 4; ++slot)
            {
                const uint8_t *entry = mbr + 446 + slot * 16;
                uint32_t first = 0;
                memcpy(&first, entry + 8, 4);
                if (entry[4] == 0xEF && first == candidate.part.first_sector)
                {
                    candidate.firmware_part_number = slot + 1;
                    break;
                }
            }
        }
        if (!candidate.firmware_part_number) continue;
        *out = candidate;
        return true;
    }
    return false;
}

extern const uint8_t _binary_dist_x86_64_fireloom_grubx64_efi_start[]
    __attribute__((weak));
extern const uint8_t _binary_dist_x86_64_fireloom_grubx64_efi_end[]
    __attribute__((weak));

bool disk_efi_boot_available(int index, int system_part_number)
{
    uintptr_t start = (uintptr_t)_binary_dist_x86_64_fireloom_grubx64_efi_start;
    uintptr_t end = (uintptr_t)_binary_dist_x86_64_fireloom_grubx64_efi_end;
    disk_partition_t selected;
    disk_esp_t esp;
    return !disk_is_system_partition(index, system_part_number) &&
           efi_boot_runtime_available() &&
           end > start && end - start <= 16u * 1024u * 1024u &&
           disk_partition_info(index, system_part_number, &selected) &&
           disk_find_esp(index, system_part_number, &esp);
}

bool disk_install_efi_bootloader(int index, int system_part_number,
                                 bool make_first)
{
    uintptr_t start = (uintptr_t)_binary_dist_x86_64_fireloom_grubx64_efi_start;
    uintptr_t end = (uintptr_t)_binary_dist_x86_64_fireloom_grubx64_efi_end;
    disk_partition_t selected;
    disk_esp_t esp;
    if (!disk_efi_boot_available(index, system_part_number) ||
        !disk_partition_info(index, system_part_number, &selected) ||
        selected.filesystem != DISK_FS_EXFAT ||
        !disk_find_esp(index, system_part_number, &esp))
        return false;
    if (!fat32_install_fireloom_efi(index, esp.part.first_sector,
                                    esp.part.sector_count,
                                    _binary_dist_x86_64_fireloom_grubx64_efi_start,
                                    (size_t)(end - start)))
        return false;
    return efi_boot_register_fireloom(esp.firmware_part_number,
                                      esp.part.first_sector,
                                      esp.part.sector_count,
                                      esp.signature, esp.mbr_type,
                                      esp.signature_type, make_first);
}
