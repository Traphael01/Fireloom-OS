// Fire Loom exFAT Implementation - COMPLETE
#include "exfat.h"
#include "string.h"
#include "malloc.h"
#include "ata.h"

extern void serial_puts(const char *s);
extern void serial_puthex(uint64_t v);

static bool exfat_read_sector(const exfat_mount_t *mount, uint32_t lba, uint8_t *buffer);
static bool exfat_write_sector(const exfat_mount_t *mount, uint32_t lba, uint8_t *buffer);

// Scrive un settore FAT e lo rilegge per verifica (retry se non atterra).
static bool exfat_fat_write_verify(exfat_mount_t *mount, uint32_t fat_sector,
                                   uint8_t *sector_buf)
{
    for (int attempt = 0; attempt < 4; attempt++)
    {
        if (!exfat_write_sector(mount, fat_sector, sector_buf))
            continue;
        uint8_t check[EXFAT_SECTOR_SIZE];
        if (!exfat_read_sector(mount, fat_sector, check))
            continue;
        bool same = true;
        for (int i = 0; i < EXFAT_SECTOR_SIZE; i++)
            if (check[i] != sector_buf[i]) { same = false; break; }
        if (same)
        {
            if (attempt > 0)
            {
                serial_puts("FAT-RETRY-OK\r\n");
            }
            return true;
        }
    }
    serial_puts("FAT-WRITE-FAIL\r\n");
    return false;
}

// Read sector from disk (unita' del mount, + base partizione)
static bool exfat_read_sector(const exfat_mount_t *mount, uint32_t lba, uint8_t *buffer)
{
    int drive = mount ? mount->drive : 0;
    uint64_t base = mount ? mount->base_lba : 0;
    return ata_read_sectors_on(drive, base + lba, 1, buffer);
}

// Write sector to disk (unita' del mount, + base partizione)
static bool exfat_write_sector(const exfat_mount_t *mount, uint32_t lba, uint8_t *buffer)
{
    int drive = mount ? mount->drive : 0;
    uint64_t base = mount ? mount->base_lba : 0;
    return ata_write_sectors_on(drive, base + lba, 1, buffer);
}

// Read cluster
static uint8_t *exfat_read_cluster(exfat_mount_t *mount, uint32_t cluster)
{
    if (cluster < EXFAT_MIN_CLUSTER || !mount->mounted)
        return NULL;

    uint8_t *buffer = (uint8_t *)malloc(mount->cluster_size);
    if (!buffer) return NULL;

    uint32_t sectors_per_cluster = 1u << mount->boot.sectors_per_cluster_shift;
    uint32_t cluster_lba = mount->boot.cluster_heap_offset +
                           ((cluster - EXFAT_MIN_CLUSTER) * sectors_per_cluster);

    for (uint32_t i = 0; i < sectors_per_cluster; i++)
    {
        if (!exfat_read_sector(mount, cluster_lba + i, buffer + (i * EXFAT_SECTOR_SIZE)))
        {
            free(buffer);
            return NULL;
        }
    }
    return buffer;
}

// Write cluster
static bool exfat_write_cluster(exfat_mount_t *mount, uint32_t cluster, uint8_t *data)
{
    if (cluster < EXFAT_MIN_CLUSTER || !mount->mounted) return false;

    uint32_t sectors_per_cluster = 1u << mount->boot.sectors_per_cluster_shift;
    uint32_t cluster_lba = mount->boot.cluster_heap_offset +
                           ((cluster - EXFAT_MIN_CLUSTER) * sectors_per_cluster);

    for (uint32_t i = 0; i < sectors_per_cluster; i++)
    {
        if (!exfat_write_sector(mount, cluster_lba + i, data + (i * EXFAT_SECTOR_SIZE)))
            return false;
    }
    return true;
}

// Get next cluster from FAT
static uint32_t exfat_get_next_cluster(exfat_mount_t *mount, uint32_t cluster)
{
    if (!mount->mounted) return 0;

    uint32_t fat_offset = cluster * 4;
    uint32_t fat_sector = mount->boot.fat_offset + (fat_offset / EXFAT_SECTOR_SIZE);
    uint32_t sector_offset = fat_offset % EXFAT_SECTOR_SIZE;

    uint8_t sector_buf[EXFAT_SECTOR_SIZE];
    if (!exfat_read_sector(mount, fat_sector, sector_buf)) return 0;

    uint32_t next = *((uint32_t *)(sector_buf + sector_offset));
    if (next >= 0xFFFFFFF8) return 0;
    return next;
}

bool exfat_mount_at(exfat_mount_t *mount, int drive, uint64_t base)
{
    if (!mount) return false;
    mount->drive = drive;
    mount->mounted = false;
    mount->base_lba = base;

    uint8_t boot_buf[EXFAT_SECTOR_SIZE];
    if (!exfat_read_sector(mount, 0, boot_buf)) return false;

    memcpy(&mount->boot, boot_buf, sizeof(exfat_boot_sector_t));

    if (memcmp(mount->boot.fs_name, "EXFAT   ", 8) != 0) return false;
    if (mount->boot.boot_signature != 0xAA55) return false;

    mount->cluster_size = (1 << mount->boot.bytes_per_sector_shift) *
                          (1 << mount->boot.sectors_per_cluster_shift);
    mount->mounted = true;
    return true;
}

// Mount exFAT (auto: superfloppy a LBA0, partizione MBR tipo 07, o partizione GPT).
bool exfat_mount_on(exfat_mount_t *mount, int drive)
{
    if (!mount) return false;
    uint8_t sec0[EXFAT_SECTOR_SIZE];
    if (!ata_read_sectors_on(drive, 0, 1, sec0)) return false;
    uint64_t base = 0;
    if (memcmp(sec0 + 3, "EXFAT   ", 8) != 0 &&
        sec0[510] == 0x55 && sec0[511] == 0xAA)
    {
        bool is_gpt = false;
        for (int p = 0; p < 4; p++)
        {
            uint8_t *e = sec0 + 446 + p * 16;
            if (e[4] == 0xEE) { is_gpt = true; break; }
            if (e[4] == 0x07)
            {
                uint32_t st = 0, ln = 0;
                memcpy(&st, e + 8, 4);
                memcpy(&ln, e + 12, 4);
                if (st > 0 && ln > 0) { base = st; break; }
            }
        }
        if (is_gpt)
        {
            uint8_t hdr[EXFAT_SECTOR_SIZE];
            if (ata_read_sectors_on(drive, 1, 1, hdr) &&
                memcmp(hdr, "EFI PART", 8) == 0)
            {
                uint64_t entries_lba = 0;
                uint32_t entry_count = 0, entry_size = 0;
                memcpy(&entries_lba, hdr + 72, 8);
                memcpy(&entry_count, hdr + 80, 4);
                memcpy(&entry_size, hdr + 84, 4);
                if (entry_size == 128 && entry_count > 0)
                {
                    if (entry_count > 128) entry_count = 128;
                    uint8_t esec[EXFAT_SECTOR_SIZE];
                    uint64_t cached = UINT64_MAX;
                    for (uint32_t n = 0; n < entry_count; ++n)
                    {
                        uint64_t lba = entries_lba + (n * 128u) / 512u;
                        uint32_t off = (n * 128u) % 512u;
                        if (lba != cached) {
                            if (!ata_read_sectors_on(drive, lba, 1, esec)) break;
                            cached = lba;
                        }
                        uint64_t first = 0, last = 0;
                        memcpy(&first, esec + off + 32, 8);
                        memcpy(&last, esec + off + 40, 8);
                        if (!first || last < first) continue;
                        uint8_t vbr[EXFAT_SECTOR_SIZE];
                        if (ata_read_sectors_on(drive, first, 1, vbr) &&
                            memcmp(vbr + 3, "EXFAT   ", 8) == 0 &&
                            vbr[510] == 0x55 && vbr[511] == 0xAA)
                        {
                            base = first;
                            break;
                        }
                    }
                }
            }
        }
        if (!base) return false;
    }
    return exfat_mount_at(mount, drive, base);
}

bool exfat_mount(exfat_mount_t *mount)
{
    return exfat_mount_on(mount, 0);
}

void exfat_unmount(exfat_mount_t *mount) { mount->mounted = false; }

// UTF-16 to ASCII
static void utf16_to_ascii(uint16_t *utf16, char *ascii, int max_len)
{
    for (int i = 0; i < max_len; i++)
    {
        if (utf16[i] == 0) { ascii[i] = '\0'; return; }
        ascii[i] = (char)(utf16[i] & 0xFF);
    }
    ascii[max_len] = '\0';
}

// ASCII to UTF-16
static void ascii_to_utf16(const char *ascii, uint16_t *utf16, int max_len)
{
    for (int i = 0; i < max_len; i++)
    {
        utf16[i] = (uint8_t)ascii[i];
        if (ascii[i] == '\0') break;
    }
}

// Read directory
int exfat_read_dir(exfat_mount_t *mount, uint32_t cluster, exfat_file_info_t *files, int max_files)
{
    if (!mount->mounted) return -1;

    int file_count = 0;
    uint32_t current_cluster = cluster;

    while (current_cluster != 0 && file_count < max_files)
    {
        uint8_t *cluster_data = exfat_read_cluster(mount, current_cluster);
        if (!cluster_data) break;

        exfat_dentry_t *entries = (exfat_dentry_t *)cluster_data;
        int entries_per_cluster = mount->cluster_size / sizeof(exfat_dentry_t);

        for (int i = 0; i < entries_per_cluster && file_count < max_files; i++)
        {
            exfat_dentry_t *entry = &entries[i];
            if (entry->type == EXFAT_TYPE_END) { free(cluster_data); return file_count; }
            if (entry->type == EXFAT_TYPE_FILE)
            {
                exfat_file_dentry_t *file_entry = (exfat_file_dentry_t *)entry;
                if (i + 2 >= entries_per_cluster) break;

                exfat_stream_dentry_t *stream = (exfat_stream_dentry_t *)&entries[i + 1];
                exfat_name_dentry_t   *name   = (exfat_name_dentry_t   *)&entries[i + 2];

                if (stream->type == EXFAT_TYPE_STREAM && name->type == EXFAT_TYPE_FILENAME)
                {
                    exfat_file_info_t *file = &files[file_count];
                    utf16_to_ascii(name->name, file->name, 15);
                    file->size          = stream->data_length;
                    file->first_cluster = stream->first_cluster;
                    file->attributes    = file_entry->attributes;
                    file->is_directory  = (file->attributes & EXFAT_ATTR_DIRECTORY) != 0;
                    file_count++;
                }
                i += file_entry->num_secondary;
            }
        }

        free(cluster_data);
        current_cluster = exfat_get_next_cluster(mount, current_cluster);
    }
    return file_count;
}

// Read file
int exfat_read_file(exfat_mount_t *mount, exfat_file_info_t *file, uint8_t *buffer, uint32_t size)
{
    if (!mount->mounted || !file || !buffer) return -1;

    uint32_t bytes_read    = 0;
    uint32_t bytes_to_read = (size < file->size) ? size : (uint32_t)file->size;
    uint32_t current_cluster = file->first_cluster;

    while (current_cluster != 0 && bytes_read < bytes_to_read)
    {
        uint8_t *cluster_data = exfat_read_cluster(mount, current_cluster);
        if (!cluster_data) break;

        uint32_t to_copy = mount->cluster_size;
        if (bytes_read + to_copy > bytes_to_read) to_copy = bytes_to_read - bytes_read;

        memcpy(buffer + bytes_read, cluster_data, to_copy);
        bytes_read += to_copy;
        free(cluster_data);
        current_cluster = exfat_get_next_cluster(mount, current_cluster);
    }
    return bytes_read;
}

// Read arbitrar piece of a file at 64-bit offset (streaming di file enormi,
// oltre il limite uint32_t del lettore intero). Cammina la catena FAT fino
// all'offset e copia a pezzi da 1 cluster: in RAM sta solo il buffer di
// destinazione, mai tutto il file.
uint64_t exfat_read_file_at(exfat_mount_t *mount, exfat_file_info_t *file,
                            uint64_t offset, uint8_t *buffer, uint64_t size)
{
    if (!mount || !mount->mounted || !file || !buffer) return 0;
    if (offset >= file->size || size == 0) return 0;

    uint64_t to_read = size;
    if (offset + to_read > file->size)
        to_read = file->size - offset;

    uint32_t cl_size = mount->cluster_size;
    if (cl_size == 0) return 0;
    uint32_t current_cluster = file->first_cluster;

    uint64_t skip = offset / cl_size;
    for (uint64_t i = 0; i < skip; i++)
    {
        current_cluster = exfat_get_next_cluster(mount, current_cluster);
        if (current_cluster < EXFAT_MIN_CLUSTER) return 0; // catena corta
    }

    uint64_t done = 0;
    uint32_t inner = (uint32_t)(offset % cl_size);
    while (current_cluster >= EXFAT_MIN_CLUSTER && done < to_read)
    {
        uint8_t *cdata = exfat_read_cluster(mount, current_cluster);
        if (!cdata) break;
        uint64_t avail = (uint64_t)cl_size - inner;
        uint64_t want = to_read - done;
        uint64_t cp = (avail < want) ? avail : want;
        memcpy(buffer + done, cdata + inner, (size_t)cp);
        done += cp;
        inner = 0;
        free(cdata);
        if (done < to_read)
            current_cluster = exfat_get_next_cluster(mount, current_cluster);
    }
    return done;
}

// Segna un cluster nella bitmap allocation table (Linux la pretende
// coerente con la FAT, se no fsck lamenta "marked as free").
static void exfat_bitmap_set(exfat_mount_t *mount, uint32_t cluster, bool used)
{
    if (!mount->mounted || cluster < EXFAT_MIN_CLUSTER) return;
    // Trova la entry bitmap (0x81) nel root.
    uint8_t *root = exfat_read_cluster(mount, mount->boot.root_dir_cluster);
    if (!root) return;
    uint32_t bmp_first = 0;
    int total = mount->cluster_size / sizeof(exfat_dentry_t);
    exfat_dentry_t *entries = (exfat_dentry_t *)root;
    for (int i = 0; i < total; i++)
    {
        if (entries[i].type == EXFAT_TYPE_END) break;
        if (entries[i].type == 0x81)
        {
            uint8_t *e = (uint8_t *)&entries[i];
            uint32_t fc = 0;
            memcpy(&fc, e + 20, 4);
            bmp_first = fc;
            break;
        }
    }
    free(root);
    if (bmp_first < EXFAT_MIN_CLUSTER) return;
    // Il byte del bit sta a (cluster-2)/8 dall'inizio bitmap; la bitmap
    // puo' stare su piu' cluster: cammina la catena FAT.
    uint64_t byte_off = (cluster - EXFAT_MIN_CLUSTER) / 8;
    uint8_t bit = (uint8_t)((cluster - EXFAT_MIN_CLUSTER) % 8);
    uint32_t cl = bmp_first;
    uint64_t skip = byte_off / mount->cluster_size;
    for (uint64_t k = 0; k < skip; k++)
    {
        cl = exfat_get_next_cluster(mount, cl);
        if (cl < EXFAT_MIN_CLUSTER) return;
    }
    uint8_t *data = exfat_read_cluster(mount, cl);
    if (!data) return;
    uint32_t inner = (uint32_t)(byte_off % mount->cluster_size);
    if (used) data[inner] |= (uint8_t)(1u << bit);
    else      data[inner] &= (uint8_t)~(1u << bit);
    exfat_write_cluster(mount, cl, data);
    free(data);
}

// Alloca un cluster libero nella FAT
static uint32_t exfat_alloc_cluster(exfat_mount_t *mount)
{
    uint32_t fat_sectors = mount->boot.fat_length;
    uint8_t sector_buf[EXFAT_SECTOR_SIZE];

    for (uint32_t s = 0; s < fat_sectors; s++)
    {
        if (!exfat_read_sector(mount, mount->boot.fat_offset + s, sector_buf)) return 0;

        uint32_t *entries  = (uint32_t *)sector_buf;
        uint32_t per_sector = EXFAT_SECTOR_SIZE / 4;

        for (uint32_t i = 0; i < per_sector; i++)
        {
            uint32_t cluster = s * per_sector + i;
            if (cluster < EXFAT_MIN_CLUSTER || cluster >= mount->boot.cluster_count + EXFAT_MIN_CLUSTER)
                continue;

            if (entries[i] == 0)
            {
                entries[i] = 0xFFFFFFFF;
                if (!exfat_fat_write_verify(mount, mount->boot.fat_offset + s, sector_buf))
                    return 0;
                exfat_bitmap_set(mount, cluster, true);
                uint8_t *zeroed = (uint8_t *)malloc(mount->cluster_size);
                if (zeroed) { memset(zeroed, 0, mount->cluster_size); exfat_write_cluster(mount, cluster, zeroed); free(zeroed); }
                return cluster;
            }
        }
    }
    return 0;
}

// Hash nome (stile exFAT, su UTF-16 upper).
static uint16_t exfat_name_hash_u16(const uint16_t *name, int len)
{
    uint16_t h = 0;
    for (int i = 0; i < len; i++)
    {
        uint16_t c = name[i];
        if (c >= 'a' && c <= 'z') c -= 32;
        h = (uint16_t)(((h << 15) | (h >> 1)) + (c & 0xFF));
        h = (uint16_t)(((h << 15) | (h >> 1)) + ((c >> 8) & 0xFF));
    }
    return h;
}

// Checksum delle entry (16 bit, salta i byte 2-3 della file entry).
static uint16_t exfat_entry_checksum(const uint8_t *blob)
{
    uint16_t sum = 0;
    for (int i = 0; i < 96; i++)
    {
        if (i == 2 || i == 3) continue;
        sum = (uint16_t)(((sum << 15) | (sum >> 1)) + blob[i]);
    }
    return sum;
}

// Aggiunge una entry in una directory
static bool exfat_add_entry(exfat_mount_t *mount, uint32_t dir_cluster, const char *name,
                             uint32_t first_cluster, uint64_t size, uint16_t attributes)
{
    if (!name || !name[0]) return false;
    size_t namelen = strlen(name);
    if (namelen == 0 || namelen > 15) return false;

    uint8_t *cluster_data = exfat_read_cluster(mount, dir_cluster);
    if (!cluster_data) return false;

    exfat_dentry_t *entries = (exfat_dentry_t *)cluster_data;
    int total = mount->cluster_size / sizeof(exfat_dentry_t);

    // Servono TRE slot consecutivi liberi (file+stream+nome): gli slot
    // i+1/i+2 vanno controllati, se no si calpestano bitmap/upcase/file vivi.
    for (int i = 0; i + 2 < total; i++)
    {
        bool free0 = entries[i].type == 0x00 || !(entries[i].type & 0x80);
        bool free1 = entries[i + 1].type == 0x00 || !(entries[i + 1].type & 0x80);
        bool free2 = entries[i + 2].type == 0x00 || !(entries[i + 2].type & 0x80);
        if (!(free0 && free1 && free2))
        {
            if (entries[i].type == 0x00) break; // END: oltre non c'e' nulla
            continue;
        }
        {
            exfat_file_dentry_t   *fe = (exfat_file_dentry_t *)&entries[i];
            exfat_stream_dentry_t *se = (exfat_stream_dentry_t *)&entries[i + 1];
            exfat_name_dentry_t   *ne = (exfat_name_dentry_t *)&entries[i + 2];
            memset(fe, 0, sizeof(exfat_dentry_t));
            fe->type          = EXFAT_TYPE_FILE;
            fe->num_secondary = 2;
            fe->attributes    = attributes;

            memset(se, 0, sizeof(exfat_dentry_t));
            se->type              = EXFAT_TYPE_STREAM;
            se->flags             = 0x01;
            se->name_length       = (uint8_t)namelen;
            se->first_cluster     = first_cluster;
            se->data_length       = size;
            se->valid_data_length = size;

            memset(ne, 0, sizeof(exfat_dentry_t));
            ne->type  = EXFAT_TYPE_FILENAME;
            ne->flags = 0x00;
            ascii_to_utf16(name, ne->name, 15);

            se->name_hash = exfat_name_hash_u16(ne->name, (int)namelen);
            fe->checksum  = exfat_entry_checksum((const uint8_t *)fe);

            exfat_write_cluster(mount, dir_cluster, cluster_data);
            free(cluster_data);
            return true;
        }
    }

    free(cluster_data);
    return false;
}

// ─── Crea cartella — controlla duplicati ─────────────────────────────────────
bool exfat_create_dir_in(exfat_mount_t *mount, uint32_t dir_cluster, const char *name)
{
    if (!mount->mounted || !name) return false;

    // Controlla se esiste già qualcosa con lo stesso nome
    exfat_file_info_t existing;
    if (exfat_find_in(mount, dir_cluster, name, &existing))
        return false;   // già esiste — rifiuta

    uint32_t cluster = exfat_alloc_cluster(mount);
    if (!cluster) return false;
    // Le directory riportano DataLength = un cluster (come mkfs.exfat),
    // non 0: se no fsck lamenta "size 0, but first cluster set".
    return exfat_add_entry(mount, dir_cluster, name, cluster,
                           mount->cluster_size, EXFAT_ATTR_DIRECTORY);
}

bool exfat_create_dir(exfat_mount_t *mount, const char *name)
{
    return exfat_create_dir_in(mount, mount->boot.root_dir_cluster, name);
}

// ─── Scrivi file — controlla duplicati ───────────────────────────────────────
// Libera un'intera catena FAT a partire da first (prima si liberava solo il
// primo cluster: ogni delete/sovrascrittura perdeva il resto sul disco).
// Best-effort: su lettura FAT fallita si ferma (niente corruzione).
static void exfat_free_chain(exfat_mount_t *mount, uint32_t first)
{
    uint32_t cl = first;
    // Tetto anti-loop: FAT corrotta con ciclo (A->B->A) si ferma qui.
    uint32_t guard = mount->boot.cluster_count + 16;
    while (cl >= EXFAT_MIN_CLUSTER && guard-- > 0)
    {
        uint32_t nxt = exfat_get_next_cluster(mount, cl); // 0 = fine/illeggibile
        uint32_t fat_offset = cl * 4;
        uint32_t fat_sector = mount->boot.fat_offset + (fat_offset / EXFAT_SECTOR_SIZE);
        uint32_t sector_off = fat_offset % EXFAT_SECTOR_SIZE;
        uint8_t fat_buf[EXFAT_SECTOR_SIZE];
        if (exfat_read_sector(mount, fat_sector, fat_buf))
        {
            *((uint32_t *)(fat_buf + sector_off)) = 0;
            exfat_fat_write_verify(mount, fat_sector, fat_buf);
            exfat_bitmap_set(mount, cl, false);
        }
        if (nxt < EXFAT_MIN_CLUSTER) break;
        cl = nxt;
    }
}

bool exfat_write_file_in(exfat_mount_t *mount, uint32_t dir_cluster, const char *name,
                          const uint8_t *data, uint32_t size)
{
    if (!mount->mounted || !name || !data) return false;

    // Se esiste già un file con lo stesso nome, cancellalo prima
    // (sovrascrittura — comportamento atteso per write)
    exfat_file_info_t existing;
    if (exfat_find_in(mount, dir_cluster, name, &existing))
    {
        // È una directory? Non sovrascrivere
        if (existing.is_directory) return false;
        // Altrimenti cancella e riscrivi
        exfat_delete_file_in(mount, dir_cluster, name);
    }

    uint32_t first_cluster = 0;
    uint32_t prev_cluster  = 0;
    uint32_t bytes_written = 0;

    while (bytes_written < size)
    {
        uint32_t cluster = exfat_alloc_cluster(mount);
        // Disco pieno (o FAT illeggibile): libera la catena parziale, se no
        // ogni scrittura fallita perde cluster per sempre.
        if (!cluster)
        {
            if (first_cluster) exfat_free_chain(mount, first_cluster);
            return false;
        }

        if (first_cluster == 0) first_cluster = cluster;

        if (prev_cluster != 0)
        {
            uint32_t fat_offset = prev_cluster * 4;
            uint32_t fat_sector = mount->boot.fat_offset + (fat_offset / EXFAT_SECTOR_SIZE);
            uint32_t sector_off = fat_offset % EXFAT_SECTOR_SIZE;
            uint8_t fat_buf[EXFAT_SECTOR_SIZE];
            if (!exfat_read_sector(mount, fat_sector, fat_buf))
            {
                exfat_free_chain(mount, first_cluster);
                return false;
            }
            *((uint32_t *)(fat_buf + sector_off)) = cluster;
            if (!exfat_fat_write_verify(mount, fat_sector, fat_buf))
            {
                exfat_free_chain(mount, first_cluster);
                return false;
            }
        }

        uint8_t *buf = (uint8_t *)malloc(mount->cluster_size);
        if (!buf)
        {
            exfat_free_chain(mount, first_cluster);
            return false;
        }
        memset(buf, 0, mount->cluster_size);
        uint32_t to_copy = size - bytes_written;
        if (to_copy > mount->cluster_size) to_copy = mount->cluster_size;
        memcpy(buf, data + bytes_written, to_copy);
        exfat_write_cluster(mount, cluster, buf);
        free(buf);

        bytes_written += to_copy;
        prev_cluster   = cluster;
    }

    if (first_cluster == 0) return false;
    // Directory piena (niente 3 slot): senza cleanup i dati resterebbero
    // orfani su disco. Libera tutto e fallisci pulito.
    if (!exfat_add_entry(mount, dir_cluster, name, first_cluster, size, EXFAT_ATTR_ARCHIVE))
    {
        exfat_free_chain(mount, first_cluster);
        return false;
    }
    return true;
}

bool exfat_write_file(exfat_mount_t *mount, const char *name, const uint8_t *data, uint32_t size)
{
    return exfat_write_file_in(mount, mount->boot.root_dir_cluster, name, data, size);
}

// ─── Delete file ─────────────────────────────────────────────────────────────
bool exfat_delete_file_in(exfat_mount_t *mount, uint32_t dir_cluster, const char *name)
{
    if (!mount->mounted || !name) return false;

    uint8_t *cluster_data = exfat_read_cluster(mount, dir_cluster);
    if (!cluster_data) return false;

    exfat_dentry_t *entries = (exfat_dentry_t *)cluster_data;
    int total = mount->cluster_size / sizeof(exfat_dentry_t);

    for (int i = 0; i < total - 2; i++)
    {
        if (entries[i].type == EXFAT_TYPE_FILE)
        {
            exfat_file_dentry_t   *fe = (exfat_file_dentry_t   *)&entries[i];
            exfat_stream_dentry_t *se = (exfat_stream_dentry_t *)&entries[i + 1];
            exfat_name_dentry_t   *ne = (exfat_name_dentry_t   *)&entries[i + 2];

            char entry_name[16] = {0};
            for (int j = 0; j < 15 && ne->name[j]; j++)
                entry_name[j] = (char)(ne->name[j] & 0xFF);

            if (strcmp(entry_name, name) == 0)
            {
                entries[i].type     &= 0x7F;
                entries[i + 1].type &= 0x7F;
                entries[i + 2].type &= 0x7F;

                uint32_t del_cluster = se->first_cluster;
                if (del_cluster >= EXFAT_MIN_CLUSTER)
                    exfat_free_chain(mount, del_cluster);

                exfat_write_cluster(mount, dir_cluster, cluster_data);
                free(cluster_data);
                return true;
            }
            i += fe->num_secondary;
        }
    }

    free(cluster_data);
    return false;
}

bool exfat_delete_file(exfat_mount_t *mount, const char *name)
{
    return exfat_delete_file_in(mount, mount->boot.root_dir_cluster, name);
}

// ─── Find in directory ────────────────────────────────────────────────────────
bool exfat_find_in(exfat_mount_t *mount, uint32_t dir_cluster, const char *name, exfat_file_info_t *file)
{
    if (!mount->mounted || !name) return false;

    exfat_file_info_t files[64];
    int count = exfat_read_dir(mount, dir_cluster, files, 64);

    for (int i = 0; i < count; i++)
    {
        if (strcmp(files[i].name, name) == 0)
        {
            memcpy(file, &files[i], sizeof(exfat_file_info_t));
            return true;
        }
    }
    return false;
}

// ─── Resolve path ─────────────────────────────────────────────────────────────
// out_size = capienza di out_name (con '\0'): se il basename non entra,
// fallisce invece di sforare lo stack del chiamante (tail[64] vs fname[256).
bool exfat_resolve_path(exfat_mount_t *mount, uint32_t start_cluster, const char *path,
                         uint32_t *out_dir_cluster, char *out_name, size_t out_size)
{
    if (!mount->mounted || !path || !out_name || out_size == 0) return false;

    char buf[256];
    int len = 0;
    while (path[len] && len < 255) { buf[len] = path[len]; len++; }
    buf[len] = '\0';

    int last_slash = -1;
    for (int i = 0; i < len; i++)
        if (buf[i] == '/') last_slash = i;

    if (last_slash == -1)
    {
        *out_dir_cluster = start_cluster;
        if ((size_t)len + 1 > out_size) return false;
        for (int i = 0; i <= len; i++) out_name[i] = buf[i];
        return true;
    }

    buf[last_slash] = '\0';
    uint32_t cur = start_cluster;
    char *part = buf;

    while (1)
    {
        char *next_slash = part;
        while (*next_slash && *next_slash != '/') next_slash++;
        bool has_next = (*next_slash == '/');
        if (has_next) *next_slash = '\0';

        exfat_file_info_t entry;
        if (!exfat_find_in(mount, cur, part, &entry) || !entry.is_directory)
            return false;
        cur = entry.first_cluster;

        if (!has_next) break;
        part = next_slash + 1;
    }

    *out_dir_cluster = cur;
    const char *fname = buf + last_slash + 1;
    int fi = 0;
    while (fname[fi] && (size_t)fi + 1 < out_size) { out_name[fi] = fname[fi]; fi++; }
    if (fname[fi]) return false; // basename piu' lungo del buffer: no truncate
    out_name[fi] = '\0';
    return true;
}

bool exfat_find_file(exfat_mount_t *mount, const char *path, exfat_file_info_t *file)
{
    if (!mount->mounted || !path) return false;
    if (path[0] == '/') path++;
    return exfat_find_in(mount, mount->boot.root_dir_cluster, path, file);
}

// ─── Rename — controlla duplicati ────────────────────────────────────────────
bool exfat_rename(exfat_mount_t *mount, uint32_t dir_cluster, const char *old_name, const char *new_name)
{
    if (!mount->mounted || !old_name || !new_name) return false;

    // Rifiuta se il nuovo nome esiste già nella stessa directory
    exfat_file_info_t existing;
    if (exfat_find_in(mount, dir_cluster, new_name, &existing))
        return false;   // nome già in uso
    // Nomi oltre 15 caratteri non stanno nella entry (hash/checksum
    // sarebbero incoerenti): rifiuta invece di troncare.
    if (strlen(new_name) > 15) return false;

    uint8_t *cluster_data = exfat_read_cluster(mount, dir_cluster);
    if (!cluster_data) return false;

    exfat_dentry_t *entries = (exfat_dentry_t *)cluster_data;
    int total = mount->cluster_size / sizeof(exfat_dentry_t);

    for (int i = 0; i < total - 2; i++)
    {
        if (entries[i].type == EXFAT_TYPE_FILE)
        {
            exfat_file_dentry_t   *fe = (exfat_file_dentry_t   *)&entries[i];
            exfat_stream_dentry_t *se = (exfat_stream_dentry_t *)&entries[i + 1];
            exfat_name_dentry_t   *ne = (exfat_name_dentry_t   *)&entries[i + 2];

            char entry_name[16] = {0};
            for (int j = 0; j < 15 && ne->name[j]; j++)
                entry_name[j] = (char)(ne->name[j] & 0xFF);

            if (strcmp(entry_name, old_name) == 0)
            {
                memset(ne->name, 0, sizeof(ne->name));
                ascii_to_utf16(new_name, ne->name, 15);
                se->name_length = (uint8_t)strlen(new_name);
                // Hash + checksum ricalcolati sul nuovo nome (come in
                // add_entry): senza, altri OS/strumenti vedono entry
                // incoerenti.
                se->name_hash = exfat_name_hash_u16(ne->name, se->name_length);
                fe->checksum = exfat_entry_checksum((const uint8_t *)fe);
                exfat_write_cluster(mount, dir_cluster, cluster_data);
                free(cluster_data);
                return true;
            }
            i += fe->num_secondary;
        }
    }

    free(cluster_data);
    return false;
}

// ─── Move ─────────────────────────────────────────────────────────────────────
bool exfat_move(exfat_mount_t *mount, uint32_t src_dir, const char *name, uint32_t dst_dir)
{
    if (!mount->mounted || !name) return false;

    // Controlla duplicato nella destinazione
    exfat_file_info_t existing;
    if (exfat_find_in(mount, dst_dir, name, &existing))
        return false;   // già esiste nella destinazione

    exfat_file_info_t info;
    if (!exfat_find_in(mount, src_dir, name, &info)) return false;

    if (!exfat_add_entry(mount, dst_dir, name, info.first_cluster, info.size, info.attributes))
        return false;

    uint8_t *cluster_data = exfat_read_cluster(mount, src_dir);
    if (!cluster_data) return false;

    exfat_dentry_t *entries = (exfat_dentry_t *)cluster_data;
    int total = mount->cluster_size / sizeof(exfat_dentry_t);

    for (int i = 0; i < total - 2; i++)
    {
        if (entries[i].type == EXFAT_TYPE_FILE)
        {
            exfat_file_dentry_t *fe = (exfat_file_dentry_t *)&entries[i];
            exfat_name_dentry_t *ne = (exfat_name_dentry_t *)&entries[i + 2];

            char entry_name[16] = {0};
            for (int j = 0; j < 15 && ne->name[j]; j++)
                entry_name[j] = (char)(ne->name[j] & 0xFF);

            if (strcmp(entry_name, name) == 0)
            {
                entries[i].type     &= 0x7F;
                entries[i + 1].type &= 0x7F;
                entries[i + 2].type &= 0x7F;
                exfat_write_cluster(mount, src_dir, cluster_data);
                free(cluster_data);
                return true;
            }
            i += fe->num_secondary;
        }
    }

    free(cluster_data);
    return false;
}

// ─── Free clusters ────────────────────────────────────────────────────────────
uint32_t exfat_free_clusters(exfat_mount_t *mount)
{
    if (!mount->mounted) return 0;

    uint32_t free_count  = 0;
    uint32_t fat_sectors = mount->boot.fat_length;
    uint8_t sector_buf[EXFAT_SECTOR_SIZE];

    for (uint32_t s = 0; s < fat_sectors; s++)
    {
        if (!exfat_read_sector(mount, mount->boot.fat_offset + s, sector_buf)) continue;

        uint32_t *entries   = (uint32_t *)sector_buf;
        uint32_t per_sector = EXFAT_SECTOR_SIZE / 4;

        for (uint32_t i = 0; i < per_sector; i++)
        {
            uint32_t cluster = s * per_sector + i;
            if (cluster < EXFAT_MIN_CLUSTER || cluster >= mount->boot.cluster_count + EXFAT_MIN_CLUSTER)
                continue;
            if (entries[i] == 0) free_count++;
        }
    }
    return free_count;
}
