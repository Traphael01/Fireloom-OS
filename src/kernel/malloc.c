// Fire Loom Memory Allocator - OPTIMIZED VERSION
// No waste, precise allocation
#include "malloc.h"
#include "paging.h"
#include "string.h"

// Keep the heap after the complete loaded kernel image and its BSS.
// La dimensione viene dalla memory map Multiboot2 (sicuro su PC reali),
// usando tutta la regione disponibile sotto i 4GB (i DMA xHCI usano
// malloc e devono restare nei 32 bit bassi: vedi dma_alloc in xhci.c).
#define HEAP_FALLBACK_SIZE (64u * 1024u * 1024u) // 64MB se nessuna mappa

#define HEAP_MAGIC 0xDEADBEEF

// Block header - MINIMALE (solo 24 byte overhead)
typedef struct block_header
{
    size_t size; // Exact size requested by user
    bool is_free;
    uint32_t magic;
    struct block_header *next;
} block_header_t;

#define HEADER_SIZE sizeof(block_header_t)

static block_header_t *heap_start = NULL;
static size_t heap_total = 0;
static size_t total_allocated = 0;
extern uint8_t __kernel_end[];

// Tag Multiboot2 che ci interessa: 6 = memory map.
#define MB2_TAG_MEMMAP 6
#define MB2_MMAP_AVAILABLE 1

typedef struct {
    uint32_t type;
    uint32_t size;
} mb2_tag_hdr_t;

typedef struct {
    uint64_t base;
    uint64_t length;
    uint32_t type;
    uint32_t reserved;
} mb2_mmap_entry_t;

void heap_init(void *mb_info)
{
    uintptr_t start = ((uintptr_t)__kernel_end + 0xFFF) & ~(uintptr_t)0xFFF;
    size_t size = HEAP_FALLBACK_SIZE;

    if (mb_info)
    {
        uint32_t mb_total = *(uint32_t *)mb_info;
        // Sanity sul puntatore multiboot: se spazzatura, fallback 64MB.
        if (mb_total >= 8 && mb_total <= 65536)
        {
        uint8_t *ptr = (uint8_t *)mb_info + 8;
        uint8_t *end = (uint8_t *)mb_info + mb_total;
        while (ptr + 8 <= end)
        {
            mb2_tag_hdr_t *tag = (mb2_tag_hdr_t *)ptr;
            if (tag->type == 0 || tag->size < 8)
                break;
            if (tag->type == MB2_TAG_MEMMAP && tag->size >= 16)
            {
                uint32_t entry_size = *(uint32_t *)(ptr + 8);
                uint8_t *e = ptr + 16;
                uint8_t *tag_end = ptr + tag->size;
                if (entry_size >= sizeof(mb2_mmap_entry_t))
                {
                    while (e + sizeof(mb2_mmap_entry_t) <= tag_end)
                    {
                        mb2_mmap_entry_t *m = (mb2_mmap_entry_t *)e;
                        if (m->type == MB2_MMAP_AVAILABLE)
                        {
                            uint64_t r_start = m->base;
                            uint64_t r_end = m->base + m->length;
                            // La regione deve contenere l'inizio heap...
                            if (r_start <= (uint64_t)start && (uint64_t)start < r_end)
                            {
                                // ...e restare sotto i 4GB per i DMA a 32 bit.
                                uint64_t cap = r_end;
                                if (cap > 0x100000000ull)
                                    cap = 0x100000000ull;
                                if (cap > (uint64_t)start + 1024 * 1024)
                                {
                                    uint64_t avail = cap - (uint64_t)start;
                                    size = (size_t)avail;
                                }
                            }
                        }
                        e += entry_size;
                    }
                }
            }
            ptr += (tag->size + 7) & ~7u;
        }
        } // fine sanity multiboot (altrimenti fallback 64MB)
    }

    heap_total = size;
    heap_start = (block_header_t *)start;
    heap_start->size = heap_total - HEADER_SIZE;
    heap_start->is_free = true;
    heap_start->magic = HEAP_MAGIC;
    heap_start->next = NULL;
    total_allocated = 0;
}

static block_header_t *find_in(block_header_t *head, size_t size,
                               size_t maxscan)
{
    block_header_t *current = head;

    // Tetto anti-loop: con heap corrotta (next ciclico) qui gireremmo per
    // sempre impallando tutto. Oltre maxscan si ritorna NULL (fallimento
    // pulito) invece di bloccarsi.
    while (current != NULL && maxscan-- > 0)
    {
        if (current->magic != HEAP_MAGIC)
        {
            return NULL; // Heap corruption
        }

        if (current->is_free && current->size >= size)
        {
            return current;
        }

        current = current->next;
    }

    return NULL;
}

// Blocchi minimi da 32 byte: piu' di total/32 blocchi non possono esistere.
static size_t scan_cap(size_t total)
{
    size_t cap = total / 32 + 64;
    return cap < 64 ? 64 : cap;
}

static block_header_t *find_free_block(size_t size)
{
    return find_in(heap_start, size, scan_cap(heap_total));
}

static void split_block(block_header_t *block, size_t size)
{
    // Split ONLY if remainder >= 32 bytes (avoid tiny fragments)
    if (block->size >= size + HEADER_SIZE + 32)
    {
        block_header_t *new_block = (block_header_t *)((uint8_t *)block + HEADER_SIZE + size);
        new_block->size = block->size - size - HEADER_SIZE;
        new_block->is_free = true;
        new_block->magic = HEAP_MAGIC;
        new_block->next = block->next;

        block->size = size;
        block->next = new_block;
    }
    // Else: don't split, give entire block (minimal waste)
}

static void merge_from(block_header_t *head, size_t maxscan)
{
    block_header_t *current = head;

    while (current != NULL && current->next != NULL && maxscan-- > 0)
    {
        // next con magic sbagliato = heap corrotta oltre questo punto:
        // non fondere e non avanzare (fail contenuto invece di fondere
        // spazzatura o girare a vuoto).
        if (current->next->magic != HEAP_MAGIC)
            break;
        if (current->is_free && current->next->is_free)
        {
            current->size += HEADER_SIZE + current->next->size;
            current->next = current->next->next;
        }
        else
        {
            current = current->next;
        }
    }
}

static void merge_free_blocks(void)
{
    merge_from(heap_start, scan_cap(heap_total));
}

void *malloc(size_t size)
{
    if (size == 0)
    {
        return NULL;
    }

    if (heap_start == NULL)
    {
        heap_init(NULL);
    }

    // Allinea a 8 byte: puntatori con tag (mp_obj_t) e struct con membri
    // a 64 bit richiedono i 3 bit bassi liberi; senza, split successivi
    // disallineano tutto l'heap (salti selvaggi tipo RIP=0x0F).
    size = (size + 7u) & ~(size_t)7u;
    if (size == 0)
    {
        size = 8;
    }

    // Sanity check - prevent absurd allocations
    if (size > heap_total)
    {
        return NULL; // Impossibile
    }

    block_header_t *block = find_free_block(size);
    if (block == NULL)
    {
        return NULL; // Out of memory
    }

    split_block(block, size);

    block->is_free = false;
    total_allocated += block->size;

    return (void *)((uint8_t *)block + HEADER_SIZE);
}

void free(void *ptr)
{
    if (ptr == NULL)
    {
        return;
    }

    block_header_t *block = (block_header_t *)((uint8_t *)ptr - HEADER_SIZE);

    if (block->magic != HEAP_MAGIC)
    {
        return; // Invalid pointer
    }

    if (block->is_free)
    {
        return; // Double free - ignore
    }

    block->is_free = true;
    total_allocated -= block->size;

    merge_free_blocks();
}

void *realloc(void *ptr, size_t size)
{
    if (ptr == NULL)
    {
        return malloc(size);
    }

    if (size == 0)
    {
        free(ptr);
        return NULL;
    }

    block_header_t *block = (block_header_t *)((uint8_t *)ptr - HEADER_SIZE);

    if (block->magic != HEAP_MAGIC)
    {
        return NULL;
    }

    if (size <= block->size)
    {
        return ptr; // Fits, no need to move
    }

    void *new_ptr = malloc(size);
    if (new_ptr == NULL)
    {
        return NULL;
    }

    memcpy(new_ptr, ptr, block->size);
    free(ptr);

    return new_ptr;
}

void *calloc(size_t num, size_t size)
{
    // Guardia overflow num*size: senza, total avvolge e malloc+memset
    // vanno fuori misura corrompendo l'heap. Fail pulito (NULL).
    if (size != 0 && num > (size_t)-1 / size)
        return NULL;
    size_t total = num * size;
    void *ptr = malloc(total);

    if (ptr != NULL)
    {
        memset(ptr, 0, total);
    }

    return ptr;
}

void heap_stats(size_t *total, size_t *used, size_t *free_mem)
{
    *total = heap_total;
    *used = total_allocated;
    *free_mem = heap_total - total_allocated;
}

// ─── High heap: RAM sopra i 4GB ─────────────────────────────────────────────
// Stesso schema first-fit dell'heap basso, ma in arene separate mappate
// on-demand con paging_map_range. malloc() basso resta tutto sotto i 4GB
// (DMA-safe per xHCI); qui va solo roba grossa (heap Python, file, Doom).

#define BIG_MAX_ARENAS 8
#define BIG_MIN_REGION (4u * 1024u * 1024u) // salta frammenti < 4MB
#define BIG_MAX_TOTAL (16ull * 1024ull * 1024ull * 1024ull) // tetto mapping

typedef struct
{
    block_header_t *head;
    uintptr_t base;
    size_t total;
    size_t used;
    bool active;
} big_arena_t;

static big_arena_t big_arenas[BIG_MAX_ARENAS];
static int big_arena_count = 0;

void bigheap_init(void *mb_info)
{
    for (int i = 0; i < BIG_MAX_ARENAS; i++)
    {
        big_arenas[i].head = NULL;
        big_arenas[i].active = false;
    }
    big_arena_count = 0;
    if (!mb_info)
        return;

    uint64_t mapped_total = 0;
    uint32_t mb_total = *(uint32_t *)mb_info;
    if (mb_total < 8 || mb_total > 65536)
        return; // sanity come heap_init
    uint8_t *ptr = (uint8_t *)mb_info + 8;
    uint8_t *end = (uint8_t *)mb_info + mb_total;
    while (ptr + 8 <= end && big_arena_count < BIG_MAX_ARENAS)
    {
        mb2_tag_hdr_t *tag = (mb2_tag_hdr_t *)ptr;
        if (tag->type == 0 || tag->size < 8)
            break;
        if (tag->type == MB2_TAG_MEMMAP && tag->size >= 16)
        {
            uint32_t entry_size = *(uint32_t *)(ptr + 8);
            uint8_t *e = ptr + 16;
            uint8_t *tag_end = ptr + tag->size;
            if (entry_size >= sizeof(mb2_mmap_entry_t))
            {
                while (e + sizeof(mb2_mmap_entry_t) <= tag_end &&
                       big_arena_count < BIG_MAX_ARENAS)
                {
                    mb2_mmap_entry_t *m = (mb2_mmap_entry_t *)e;
                    if (m->type == MB2_MMAP_AVAILABLE &&
                        m->base >= 0x100000000ull &&
                        m->length >= BIG_MIN_REGION)
                    {
                        uint64_t base = m->base;
                        uint64_t len = m->length;
                        // Allinea base su 2MB (il mapping lavora a pagine 2MB).
                        uint64_t aligned = (base + 0x1FFFFFull) & ~0x1FFFFFull;
                        if (aligned > base && aligned - base < len)
                        {
                            len -= (aligned - base);
                            base = aligned;
                        }
                        if (len >= BIG_MIN_REGION &&
                            mapped_total < BIG_MAX_TOTAL)
                        {
                            if (mapped_total + len > BIG_MAX_TOTAL)
                                len = BIG_MAX_TOTAL - mapped_total;
                            paging_map_range(base, (size_t)len);
                            mapped_total += len;
                            big_arena_t *a = &big_arenas[big_arena_count++];
                            a->base = (uintptr_t)base;
                            a->total = (size_t)len;
                            a->used = 0;
                            a->active = true;
                            a->head = (block_header_t *)a->base;
                            a->head->size = a->total - HEADER_SIZE;
                            a->head->is_free = true;
                            a->head->magic = HEAP_MAGIC;
                            a->head->next = NULL;
                        }
                    }
                    e += entry_size;
                }
            }
        }
        ptr += (tag->size + 7) & ~7u;
    }
}

void *big_malloc(size_t size)
{
    if (size == 0 || big_arena_count == 0)
        return NULL;
    size = (size + 7u) & ~(size_t)7u;
    if (size == 0)
        size = 8;
    for (int i = 0; i < big_arena_count; i++)
    {
        big_arena_t *a = &big_arenas[i];
        if (!a->active)
            continue;
        block_header_t *block = find_in(a->head, size, scan_cap(a->total));
        if (!block)
            continue;
        split_block(block, size);
        block->is_free = false;
        a->used += block->size;
        return (void *)((uint8_t *)block + HEADER_SIZE);
    }
    return NULL;
}

void big_free(void *ptr)
{
    if (!ptr)
        return;
    for (int i = 0; i < big_arena_count; i++)
    {
        big_arena_t *a = &big_arenas[i];
        if (!a->active)
            continue;
        uintptr_t p = (uintptr_t)ptr;
        if (p > a->base && p < a->base + a->total)
        {
            block_header_t *block = (block_header_t *)((uint8_t *)ptr - HEADER_SIZE);
            if (block->magic != HEAP_MAGIC || block->is_free)
                return;
            block->is_free = true;
            a->used -= block->size;
            merge_from(a->head, scan_cap(a->total));
            return;
        }
    }
}

void bigheap_stats(size_t *total, size_t *used, size_t *free_mem)
{
    size_t t = 0, u = 0;
    for (int i = 0; i < big_arena_count; i++)
    {
        if (!big_arenas[i].active)
            continue;
        t += big_arenas[i].total;
        u += big_arenas[i].used;
    }
    *total = t;
    *used = u;
    *free_mem = (t >= u) ? (t - u) : 0;
}
