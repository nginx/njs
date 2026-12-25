
/*
 * Copyright (C) Igor Sysoev
 * Copyright (C) Dmitry Volyntsev
 * Copyright (C) NGINX, Inc.
 */


#include <njs_main.h>

#if !(NJS_HAVE_ADDRESS_SANITIZER || NJS_HAVE_MEMORY_SANITIZER)
#include <sys/mman.h>
#if !defined(MAP_ANONYMOUS) && defined(MAP_ANON)
#define MAP_ANONYMOUS  MAP_ANON
#endif
#endif

#if (defined(MAP_ANONYMOUS)                                                   \
     && !(NJS_HAVE_ADDRESS_SANITIZER || NJS_HAVE_MEMORY_SANITIZER))
#define NJS_MP_USE_MMAP         1
#else
#define NJS_MP_USE_MMAP         0
#endif


/*
 * Two-tier page-span slab memory pool.
 *
 * All slab allocations share a 512-byte page unit so small pools keep a low
 * working set while medium allocations up to 16 KiB are served as contiguous
 * multi-page spans with O(1) segregated-fit lookup and O(1) bidirectional
 * coalescing:
 *
 * - Tier 0 (tiny slabs): up to seven small unaligned slabs allocated with
 *   plain malloc() (8, 10, 8, 16, 32, 32, 32 KiB = 138 KiB) so tiny pools,
 *   NGINX per-request VM clones, and concurrent async requests grow smoothly
 *   in the heap without stepping into 128 KiB Tier 1 segments.  Ownership is
 *   checked by one fast range check for tiny[0] plus one bounding-box check
 *   for tiny[1..6].
 *
 * - Tier 1 (aligned slabs): 64 KiB naturally aligned slabs carved lazily from
 *   growing segments (2 -> 4 -> 8 -> 16 slabs) mapped via mmap() (with
 *   malloc() fallback under sanitizers) so untouched pages do not consume RSS
 *   and released or destroyed segments return memory to the OS immediately.
 *   Slab metadata sits at offset 0 of each 64 KiB slab, so njs_mp_free()
 *   locates the slab in a single bit mask (p & ~65535) without consulting any
 *   tree or hash table.
 *
 * - Tier 2 (huge blocks): allocations > 16 KiB, alignments > 16 B, or all
 *   allocations under NJS_DEBUG_MEMORY.  Up to 4 huge blocks are tracked
 *   inline in njs_mp_t; beyond that they promote to an O(1) chained hash.
 *
 * Small chunks (<= 384 B, plus 640/768/896/1280 B once the pool grows beyond
 * the initial 18 KiB clone footprint) track free slots in a 32-bit page
 * bitmap rather than an intrusive payload freelist so neither njs_mp_alloc()
 * nor njs_mp_free() touches the user payload on the hot path.
 */


#define NJS_MP_PAGE_SHIFT       9
#define NJS_MP_PAGE_SIZE        (1U << NJS_MP_PAGE_SHIFT)
#define NJS_MP_PAGE_MASK        (NJS_MP_PAGE_SIZE - 1)

#define NJS_MP_SLAB_SHIFT       16
#define NJS_MP_SLAB_SIZE        (1U << NJS_MP_SLAB_SHIFT)
#define NJS_MP_SLAB_MASK        (NJS_MP_SLAB_SIZE - 1)
#define NJS_MP_SLAB_ALIGN       16

/*
 * sizeof(njs_mp_slab_t) + 122 * sizeof(njs_mp_page_t) <= 3072 (6 pages),
 * leaving 122 * 512 = 62464 usable bytes ending at slab + 65536.
 */
#define NJS_MP_SLAB_DATA_OFF    (6 * NJS_MP_PAGE_SIZE)
#define NJS_MP_SLAB_PAGES       122

#define NJS_MP_MAX_SPAN_PAGES   32
#define NJS_MP_MAX_SPAN_SIZE    (NJS_MP_MAX_SPAN_PAGES * NJS_MP_PAGE_SIZE)
#define NJS_MP_SPAN_BINS        32

#define NJS_MP_TINY_SLABS       7

#define NJS_MP_SEG_MIN_SLABS    2
#define NJS_MP_SEG_MAX_SLABS    16

#define NJS_MP_SLOTS            16
#define NJS_MP_SMALL_LUT_MAX    384

#define NJS_MP_HUGE_INLINE      4
#define NJS_MP_HUGE_MIN_BUCKETS 32

#define NJS_MP_MAX_HUGE_BUCKETS                                               \
    ((uint32_t) njs_min(SIZE_MAX / sizeof(njs_mp_huge_t *) / 2,               \
                        (size_t) UINT32_MAX / 2))

#define NJS_MP_PAGE_FREE_CONT   0
#define NJS_MP_PAGE_FREE_HEAD   1
#define NJS_MP_PAGE_FREE_TAIL   2
#define NJS_MP_PAGE_SMALL       3
#define NJS_MP_PAGE_SMALL_CONT  4
#define NJS_MP_PAGE_SPAN        5
#define NJS_MP_PAGE_SPAN_CONT   6

#define njs_mp_page_kind(page)  ((page)->kind_slot >> 5)
#define njs_mp_page_slot(page)  ((page)->kind_slot & 0x1F)
#define njs_mp_page_set_ks(page, kind, slot)                                  \
    ((page)->kind_slot = (uint8_t) (((kind) << 5) | ((slot) & 0x1F)))

#define njs_is_power_of_two(value)                                            \
    ((value) != 0 && ((((value) - 1) & (value)) == 0))

#if (NJS_DEBUG)
#define NJS_MP_SLAB_MAGIC       0x5A3CU
#define njs_mp_free_junk(p, size)                                             \
    njs_memset((p), 0x5A, (size))
#else
#define njs_mp_free_junk(p, size)
#endif


typedef struct njs_mp_hlink_s    njs_mp_hlink_t;
typedef struct njs_mp_slab_s     njs_mp_slab_t;
typedef struct njs_mp_segment_s  njs_mp_segment_t;
typedef struct njs_mp_huge_s     njs_mp_huge_t;


struct njs_mp_hlink_s {
    njs_mp_hlink_t              *next;
    njs_mp_hlink_t              **pprev;
};


typedef struct {
    njs_mp_hlink_t              link;

    /* Bit i == 1 means chunk i in this SMALL span is free. */
    uint32_t                    free_map;

    /* Upper 3 bits: NJS_MP_PAGE_* kind; lower 5 bits: slot or span bin. */
    uint8_t                     kind_slot;

    /* Page index in slab->pages[]. */
    uint8_t                     number;

    /*
     * Span length in pages for FREE_HEAD / FREE_TAIL / SMALL / SPAN,
     * or page offset back to the head page for SMALL_CONT.
     */
    uint8_t                     span_pages;

    uint8_t                     _pad;
} njs_mp_page_t;


struct njs_mp_slab_s {
    njs_mp_hlink_t              link;
    njs_mp_segment_t            *seg;
    u_char                      *data;
    uint16_t                    npages;
    uint16_t                    used_pages;
    uint8_t                     tier;
    uint8_t                     tiny_idx;
    uint16_t                    magic;
    njs_mp_page_t               pages[];
};


typedef char njs_mp_slab_layout_check[
    (offsetof(njs_mp_slab_t, pages)
     + NJS_MP_SLAB_PAGES * sizeof(njs_mp_page_t) <= NJS_MP_SLAB_DATA_OFF)
    ? 1 : -1];


struct njs_mp_segment_s {
    njs_mp_hlink_t              link;
#if !(NJS_MP_USE_MMAP)
    void                        *raw;
#endif
    u_char                      *base;
    uint16_t                    nslabs;
    uint16_t                    carved;
    uint16_t                    free_slabs;
};


struct njs_mp_huge_s {
    njs_mp_huge_t               *next;
    u_char                      *start;
    uint32_t                    size;
    uint8_t                     discrete;
};


typedef struct {
    uint16_t                    chunk_size;
    uint16_t                    inv_mul;    /* ceil(65536 / chunk_size) */
    uint32_t                    full_mask;
    uint8_t                     span_pages;
    uint8_t                     max_chunks;
} njs_mp_slot_info_t;


struct njs_mp_s {
    /* Cache line 0 (64 B on 64-bit): hot alloc/free control fields. */
    uintptr_t                   tiny0_start;
    size_t                      tiny0_size;
    uintptr_t                   tiny_lo;
    size_t                      tiny_span;
    njs_mp_slab_t               *tiny0;

    uint32_t                    span_bitmap;
    uint32_t                    nhuge;
    uint32_t                    huge_nbuckets;
    uint8_t                     next_seg_slabs;
    uint8_t                     tiny_mask;

    njs_mp_hlink_t              *segments;
    njs_mp_hlink_t              *free_slabs;

    njs_mp_huge_t               **huge_buckets;
    uintptr_t                   huge_min;
    uintptr_t                   huge_max;
    njs_mp_huge_t               *huge_inline[NJS_MP_HUGE_INLINE];

    njs_mp_cleanup_t            *cleanup;

    size_t                      total_size;
    size_t                      nblocks;

    uintptr_t                   tiny_start[NJS_MP_TINY_SLABS];
    size_t                      tiny_size[NJS_MP_TINY_SLABS];
    njs_mp_slab_t               *tiny[NJS_MP_TINY_SLABS];

    njs_mp_hlink_t              *slots[NJS_MP_SLOTS];
    njs_mp_hlink_t              *free_spans[NJS_MP_SPAN_BINS];
};


#if !(NJS_DEBUG_MEMORY)

/*
 * Tier 0 slab growth ladder in 512-byte pages:
 * 8 + 10 + 8 + 16 + 32 + 32 + 32 = 138 KiB usable.
 */
static const uint8_t  njs_mp_tiny_pages[NJS_MP_TINY_SLABS] = {
    16, 20, 16, 32, 64, 64, 64
};

static const njs_mp_slot_info_t  njs_mp_slot_info[NJS_MP_SLOTS] = {
    {   16, 4096, 0xFFFFFFFFU, 1, 32 },  /* slot  0:   16 B */
    {   32, 2048, 0x0000FFFFU, 1, 16 },  /* slot  1:   32 B */
    {   48, 1366, 0x000003FFU, 1, 10 },  /* slot  2:   48 B */
    {   64, 1024, 0x000000FFU, 1,  8 },  /* slot  3:   64 B */
    {   80,  820, 0x0000003FU, 1,  6 },  /* slot  4:   80 B */
    {   96,  683, 0x0000001FU, 1,  5 },  /* slot  5:   96 B */
    {  128,  512, 0x0000000FU, 1,  4 },  /* slot  6:  128 B */
    {  160,  410, 0x00000007U, 1,  3 },  /* slot  7:  160 B */
    {  192,  342, 0x0000001FU, 2,  5 },  /* slot  8:  192 B */
    {  256,  256, 0x00000003U, 1,  2 },  /* slot  9:  256 B */
    {  320,  205, 0x00000007U, 2,  3 },  /* slot 10:  320 B */
    {  384,  171, 0x0000000FU, 3,  4 },  /* slot 11:  384 B */
    {  640,  103, 0x0000000FU, 5,  4 },  /* slot 12:  640 B */
    {  768,   86, 0x00000003U, 3,  2 },  /* slot 13:  768 B */
    {  896,   74, 0x0000000FU, 7,  4 },  /* slot 14:  896 B */
    { 1280,   52, 0x00000003U, 5,  2 },  /* slot 15: 1280 B */
};


/* Maps (size + 15) >> 4 for size in [0..384] directly to a slot index. */
static const uint8_t  njs_mp_size_to_slot[25] = {
    0,  /*   0      ->  16 */
    0,  /*   1.. 16 ->  16 */
    1,  /*  17.. 32 ->  32 */
    2,  /*  33.. 48 ->  48 */
    3,  /*  49.. 64 ->  64 */
    4,  /*  65.. 80 ->  80 */
    5,  /*  81.. 96 ->  96 */
    6,  /*  97..112 -> 128 */
    6,  /* 113..128 -> 128 */
    7,  /* 129..144 -> 160 */
    7,  /* 145..160 -> 160 */
    8,  /* 161..176 -> 192 */
    8,  /* 177..192 -> 192 */
    9,  /* 193..208 -> 256 */
    9,  /* 209..224 -> 256 */
    9,  /* 225..240 -> 256 */
    9,  /* 241..256 -> 256 */
    10, /* 257..272 -> 320 */
    10, /* 273..288 -> 320 */
    10, /* 289..304 -> 320 */
    10, /* 305..320 -> 320 */
    11, /* 321..336 -> 384 */
    11, /* 337..352 -> 384 */
    11, /* 353..368 -> 384 */
    11, /* 369..384 -> 384 */
};

#endif


#if !(NJS_DEBUG_MEMORY)
static void *njs_mp_alloc_small(njs_mp_t *mp, njs_uint_t slot);
static void *njs_mp_alloc_small_slow(njs_mp_t *mp, njs_uint_t slot);
static void *njs_mp_alloc_pages(njs_mp_t *mp, njs_uint_t npages);
static njs_mp_page_t *njs_mp_alloc_span(njs_mp_t *mp, njs_uint_t npages);
static njs_mp_slab_t *njs_mp_alloc_slab(njs_mp_t *mp, njs_uint_t min_pages);
static void njs_mp_free_span(njs_mp_t *mp, njs_mp_slab_t *slab,
    njs_uint_t idx, njs_uint_t npages);
static void njs_mp_release_slab(njs_mp_t *mp, njs_mp_slab_t *slab);
#endif
static void *njs_mp_alloc_huge(njs_mp_t *mp, size_t alignment, size_t size);
static njs_int_t njs_mp_huge_insert(njs_mp_t *mp, njs_mp_huge_t *huge);
static njs_bool_t njs_mp_free_huge(njs_mp_t *mp, void *p);


#if !(NJS_DEBUG_MEMORY)

njs_inline void
njs_mp_hlist_push(njs_mp_hlink_t **head, njs_mp_hlink_t *node)
{
    njs_mp_hlink_t  *first;

    first = *head;
    node->next = first;

    if (first != NULL) {
        first->pprev = &node->next;
    }

    *head = node;
    node->pprev = head;
}


njs_inline void
njs_mp_hlist_remove(njs_mp_hlink_t *node)
{
    njs_mp_hlink_t  *next, **pprev;

    next = node->next;
    pprev = node->pprev;

    *pprev = next;

    if (next != NULL) {
        next->pprev = pprev;
    }
}


njs_inline njs_uint_t
njs_mp_ctz32(uint32_t x)
{
    return 31 - njs_leading_zeros(x & (~x + 1));
}


njs_inline njs_uint_t
njs_mp_span_bin(njs_uint_t npages)
{
    return (npages < NJS_MP_SPAN_BINS) ? (npages - 1) : (NJS_MP_SPAN_BINS - 1);
}


njs_inline njs_mp_slab_t *
njs_mp_page_slab(njs_mp_page_t *page)
{
    return (njs_mp_slab_t *)
               ((uintptr_t) page - page->number * sizeof(njs_mp_page_t)
                - offsetof(njs_mp_slab_t, pages));
}


njs_inline u_char *
njs_mp_page_addr(njs_mp_slab_t *slab, njs_mp_page_t *page)
{
    return slab->data + ((size_t) page->number << NJS_MP_PAGE_SHIFT);
}


njs_inline void
njs_mp_free_span_push(njs_mp_t *mp, njs_mp_slab_t *slab, njs_uint_t idx,
    njs_uint_t len)
{
    njs_uint_t     bin;
    njs_mp_page_t  *head, *tail;

    bin = njs_mp_span_bin(len);

    head = &slab->pages[idx];
    head->span_pages = (uint8_t) len;
    njs_mp_page_set_ks(head, NJS_MP_PAGE_FREE_HEAD, bin);

    if (len >= 2) {
        tail = &slab->pages[idx + len - 1];
        tail->span_pages = (uint8_t) len;
        njs_mp_page_set_ks(tail, NJS_MP_PAGE_FREE_TAIL, 0);
    }

    njs_mp_hlist_push(&mp->free_spans[bin], &head->link);
    mp->span_bitmap |= (1U << bin);
}


njs_inline void
njs_mp_free_span_remove(njs_mp_t *mp, njs_mp_page_t *head)
{
    njs_uint_t  bin;

    bin = njs_mp_page_slot(head);

    njs_mp_hlist_remove(&head->link);

    if (mp->free_spans[bin] == NULL) {
        mp->span_bitmap &= ~(1U << bin);
    }
}

#endif


njs_inline uint32_t
njs_mp_huge_bucket(const void *p, uint32_t mask)
{
    uintptr_t  k;

    k = (uintptr_t) p >> 4;

#if (NJS_64BIT)
    return (uint32_t) ((k * 0x9E3779B97F4A7C15ULL) >> 32) & mask;
#else
    k ^= k >> 16;
    k *= 0x45D9F3BU;
    return (uint32_t) (k ^ (k >> 16)) & mask;
#endif
}


njs_inline void
njs_mp_seg_free(njs_mp_segment_t *seg)
{
#if (NJS_MP_USE_MMAP)
    (void) munmap(seg->base, (size_t) seg->nslabs << NJS_MP_SLAB_SHIFT);
#else
    njs_free(seg->raw);
#endif
    njs_free(seg);
}


njs_mp_t *
njs_mp_create(void)
{
    njs_mp_t  *mp;

    mp = njs_zalloc(sizeof(njs_mp_t));

    if (njs_fast_path(mp != NULL)) {
        mp->next_seg_slabs = NJS_MP_SEG_MIN_SLABS;
    }

    return mp;
}


njs_bool_t
njs_mp_is_empty(njs_mp_t *mp)
{
    return (mp->nblocks == 0
            && mp->nhuge == 0
            && mp->tiny_mask == 0
            && mp->segments == NULL);
}


void
njs_mp_destroy(njs_mp_t *mp)
{
    uint32_t          i;
    njs_mp_huge_t     *huge, *hnext;
    njs_mp_hlink_t    *link, *next;
    njs_mp_cleanup_t  *c;
    njs_mp_segment_t  *seg;

    njs_debug_alloc("mp destroy\n");

    for (c = mp->cleanup; c != NULL; c = c->next) {
        if (c->handler != NULL) {
            njs_debug_alloc("mp run cleanup: @%p\n", c);
            c->handler(c->data);
        }
    }

    for (i = 0; i < NJS_MP_TINY_SLABS; i++) {
        if (mp->tiny[i] != NULL) {
            njs_free(mp->tiny[i]);
        }
    }

    for (link = mp->segments; link != NULL; link = next) {
        next = link->next;
        seg = njs_container_of(link, njs_mp_segment_t, link);
        njs_mp_seg_free(seg);
    }

    if (mp->huge_buckets != NULL) {
        for (i = 0; i < mp->huge_nbuckets; i++) {
            for (huge = mp->huge_buckets[i]; huge != NULL; huge = hnext) {
                hnext = huge->next;

                if (huge->discrete) {
                    njs_free(huge->start);
                    njs_free(huge);

                } else {
                    njs_free(huge->start);
                }
            }
        }

        njs_free(mp->huge_buckets);

    } else {
        for (i = 0; i < mp->nhuge; i++) {
            huge = mp->huge_inline[i];

            if (huge->discrete) {
                njs_free(huge->start);
                njs_free(huge);

            } else {
                njs_free(huge->start);
            }
        }
    }

    njs_free(mp);
}


void
njs_mp_stat(njs_mp_t *mp, njs_mp_stat_t *stat)
{
    stat->size = mp->total_size;
    stat->nblocks = mp->nblocks;
    stat->page_size = NJS_MP_PAGE_SIZE;
    stat->cluster_size = NJS_MP_SLAB_SIZE;
}


void *
njs_mp_alloc(njs_mp_t *mp, size_t size)
{
    njs_debug_alloc("mp alloc: %uz\n", size);

#if !(NJS_DEBUG_MEMORY)

    if (njs_fast_path(size <= NJS_MP_SMALL_LUT_MAX)) {
        return njs_mp_alloc_small(mp, njs_mp_size_to_slot[(size + 15) >> 4]);
    }

    if (size <= NJS_MP_PAGE_SIZE) {
        return njs_mp_alloc_pages(mp, 1);
    }

    /*
     * Use multi-page medium chunk slots (640/768/896/1280 B) only once the
     * pool grows past the initial 18 KiB clone footprint so tiny per-request
     * clones never pre-reserve 5-7 pages for a single njs_vm_t (880 B).
     */
    if ((mp->tiny_mask & ~3U) != 0 || mp->segments != NULL) {
        if (size <= 896) {
            if (size <= 640) {
                return njs_mp_alloc_small(mp, 12);
            }

            return njs_mp_alloc_small(mp, (size <= 768) ? 13 : 14);
        }

        if (size > 1024 && size <= 1280) {
            return njs_mp_alloc_small(mp, 15);
        }
    }

    if (size <= NJS_MP_MAX_SPAN_SIZE) {
        return njs_mp_alloc_pages(mp,
                    (njs_uint_t) ((size + NJS_MP_PAGE_MASK)
                                  >> NJS_MP_PAGE_SHIFT));
    }

#endif

    return njs_mp_alloc_huge(mp, NJS_MP_SLAB_ALIGN, size);
}


void *
njs_mp_zalloc(njs_mp_t *mp, size_t size)
{
    void  *p;

    p = njs_mp_alloc(mp, size);

    if (njs_fast_path(p != NULL)) {
        njs_memzero(p, size);
    }

    return p;
}


void *
njs_mp_align(njs_mp_t *mp, size_t alignment, size_t size)
{
    njs_debug_alloc("mp align: @%uz:%uz\n", alignment, size);

    if (njs_slow_path(!njs_is_power_of_two(alignment))) {
        return NULL;
    }

#if !(NJS_DEBUG_MEMORY)

    /* Every slab chunk and span is at least 16-byte aligned. */
    if (njs_fast_path(alignment <= NJS_MP_SLAB_ALIGN)) {
        return njs_mp_alloc(mp, size);
    }

#endif

    return njs_mp_alloc_huge(mp, alignment, size);
}


void *
njs_mp_zalign(njs_mp_t *mp, size_t alignment, size_t size)
{
    void  *p;

    p = njs_mp_align(mp, alignment, size);

    if (njs_fast_path(p != NULL)) {
        njs_memzero(p, size);
    }

    return p;
}


#if !(NJS_DEBUG_MEMORY)

static void *
njs_mp_alloc_small(njs_mp_t *mp, njs_uint_t slot)
{
    u_char                    *base;
    uint32_t                  map;
    njs_uint_t                idx;
    njs_mp_page_t             *page;
    njs_mp_hlink_t            *link;
    const njs_mp_slot_info_t  *info;

    link = mp->slots[slot];

    if (njs_fast_path(link != NULL)) {
        page = njs_container_of(link, njs_mp_page_t, link);
        info = &njs_mp_slot_info[slot];
        base = njs_mp_page_addr(njs_mp_page_slab(page), page);

        map = page->free_map;
        idx = njs_mp_ctz32(map);
        map &= map - 1;
        page->free_map = map;

        if (njs_slow_path(map == 0)) {
            njs_mp_hlist_remove(link);
        }

        return base + (size_t) idx * info->chunk_size;
    }

    return njs_mp_alloc_small_slow(mp, slot);
}


static njs_noinline void *
njs_mp_alloc_small_slow(njs_mp_t *mp, njs_uint_t slot)
{
    njs_uint_t                i, npages;
    njs_mp_page_t             *page;
    const njs_mp_slot_info_t  *info;

    info = &njs_mp_slot_info[slot];
    npages = info->span_pages;

    page = njs_mp_alloc_span(mp, npages);
    if (njs_slow_path(page == NULL)) {
        return NULL;
    }

    njs_mp_page_set_ks(page, NJS_MP_PAGE_SMALL, slot);
    page->span_pages = (uint8_t) npages;
    page->free_map = info->full_mask ^ 1U;

    for (i = 1; i < npages; i++) {
        njs_mp_page_set_ks(&page[i], NJS_MP_PAGE_SMALL_CONT, 0);
        page[i].span_pages = (uint8_t) i;
    }

    njs_mp_hlist_push(&mp->slots[slot], &page->link);

    return njs_mp_page_addr(njs_mp_page_slab(page), page);
}


static void *
njs_mp_alloc_pages(njs_mp_t *mp, njs_uint_t npages)
{
    njs_mp_page_t  *page;

    page = njs_mp_alloc_span(mp, npages);
    if (njs_slow_path(page == NULL)) {
        return NULL;
    }

    njs_mp_page_set_ks(page, NJS_MP_PAGE_SPAN, 0);
    page->span_pages = (uint8_t) npages;

#if (NJS_DEBUG)
    {
        njs_uint_t  i;

        for (i = 1; i < npages; i++) {
            njs_mp_page_set_ks(&page[i], NJS_MP_PAGE_SPAN_CONT, 0);
            page[i].span_pages = (uint8_t) i;
        }
    }
#endif

    return njs_mp_page_addr(njs_mp_page_slab(page), page);
}


static njs_mp_page_t *
njs_mp_alloc_span(njs_mp_t *mp, njs_uint_t npages)
{
    uint32_t        mask;
    njs_uint_t      bin, total, rem;
    njs_mp_page_t   *page;
    njs_mp_slab_t   *slab;
    njs_mp_hlink_t  *link;

    mask = mp->span_bitmap & (~0U << (npages - 1));

    if (njs_fast_path(mask != 0)) {
        bin = njs_mp_ctz32(mask);
        link = mp->free_spans[bin];
        page = njs_container_of(link, njs_mp_page_t, link);
        slab = njs_mp_page_slab(page);

        njs_mp_free_span_remove(mp, page);

        total = page->span_pages;

        if (total > npages) {
            rem = total - npages;
            njs_mp_free_span_push(mp, slab, page->number + npages, rem);

        } else if (total >= 2) {
            /* Clear FREE_TAIL so right neighbor will not merge live span. */
            njs_mp_page_set_ks(&page[total - 1], NJS_MP_PAGE_SPAN_CONT, 0);
        }

        slab->used_pages += (uint16_t) npages;

        return page;
    }

    slab = njs_mp_alloc_slab(mp, npages);
    if (njs_slow_path(slab == NULL)) {
        return NULL;
    }

    page = &slab->pages[0];
    total = slab->npages;

    if (total > npages) {
        njs_mp_free_span_push(mp, slab, npages, total - npages);
    }

    slab->used_pages = (uint16_t) npages;

    return page;
}


static njs_mp_slab_t *
njs_mp_init_slab(njs_mp_slab_t *slab, njs_mp_segment_t *seg, u_char *data,
    njs_uint_t npages, uint8_t tier, uint8_t tiny_idx)
{
    njs_uint_t  i;

    slab->seg = seg;
    slab->data = data;
    slab->npages = (uint16_t) npages;
    slab->used_pages = 0;
    slab->tier = tier;
    slab->tiny_idx = tiny_idx;
#if (NJS_DEBUG)
    slab->magic = NJS_MP_SLAB_MAGIC;
#else
    slab->magic = 0;
#endif

    for (i = 0; i < npages; i++) {
        slab->pages[i].number = (uint8_t) i;
        slab->pages[i].kind_slot = 0;
    }

    return slab;
}


static void
njs_mp_update_tiny_bounds(njs_mp_t *mp)
{
    uintptr_t   lo, hi, end;
    njs_uint_t  i;

    lo = UINTPTR_MAX;
    hi = 0;

    for (i = 1; i < NJS_MP_TINY_SLABS; i++) {
        if (mp->tiny_size[i] != 0) {
            if (mp->tiny_start[i] < lo) {
                lo = mp->tiny_start[i];
            }

            end = mp->tiny_start[i] + mp->tiny_size[i];
            if (end > hi) {
                hi = end;
            }
        }
    }

    if (hi > lo) {
        mp->tiny_lo = lo;
        mp->tiny_span = hi - lo;

    } else {
        mp->tiny_lo = 0;
        mp->tiny_span = 0;
    }
}


static njs_mp_slab_t *
njs_mp_alloc_tiny_slab(njs_mp_t *mp, njs_uint_t idx, njs_uint_t npages)
{
    size_t         hdr, size, total;
    u_char         *data;
    njs_mp_slab_t  *slab;

    size = npages * NJS_MP_PAGE_SIZE;

#if (NJS_64BIT)
    hdr = njs_align_size(offsetof(njs_mp_slab_t, pages)
                         + npages * sizeof(njs_mp_page_t),
                         NJS_MP_SLAB_ALIGN);
    total = hdr + size;

    slab = njs_malloc(total);
    if (njs_slow_path(slab == NULL)) {
        return NULL;
    }

    data = (u_char *) slab + hdr;
#else
    /* 32-bit malloc() may be only 8-byte aligned; align data to 16 bytes. */
    hdr = offsetof(njs_mp_slab_t, pages) + npages * sizeof(njs_mp_page_t);
    total = hdr + (NJS_MP_SLAB_ALIGN - 1) + size;

    slab = njs_malloc(total);
    if (njs_slow_path(slab == NULL)) {
        return NULL;
    }

    data = njs_align_ptr((u_char *) slab + hdr, NJS_MP_SLAB_ALIGN);
#endif

    njs_mp_init_slab(slab, NULL, data, npages, 0, (uint8_t) idx);

    mp->tiny[idx] = slab;
    mp->tiny_start[idx] = (uintptr_t) data;
    mp->tiny_size[idx] = size;
    mp->tiny_mask |= (uint8_t) (1U << idx);

    if (idx == 0) {
        mp->tiny0 = slab;
        mp->tiny0_start = (uintptr_t) data;
        mp->tiny0_size = size;

    } else {
        njs_mp_update_tiny_bounds(mp);
    }

    mp->total_size += size;
    mp->nblocks++;

    return slab;
}


#if (NJS_MP_USE_MMAP)

static u_char *
njs_mp_seg_mmap(size_t size)
{
    void       *raw;
    size_t     ps, extra, prefix, suffix;
    u_char     *base;
    uintptr_t  addr, aligned;

    ps = (size_t) njs_pagesize();
    extra = (ps < NJS_MP_SLAB_SIZE) ? (NJS_MP_SLAB_SIZE - ps) : 0;

    raw = mmap(NULL, size + extra, PROT_READ | PROT_WRITE,
               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (njs_slow_path(raw == MAP_FAILED)) {
        return NULL;
    }

    addr = (uintptr_t) raw;
    aligned = (addr + NJS_MP_SLAB_MASK) & ~(uintptr_t) NJS_MP_SLAB_MASK;
    prefix = (size_t) (aligned - addr);
    base = (u_char *) raw + prefix;

    if (prefix != 0) {
        (void) munmap(raw, prefix);
    }

    suffix = extra - prefix;
    if (suffix != 0) {
        (void) munmap(base + size, suffix);
    }

    return base;
}

#endif


static njs_mp_slab_t *
njs_mp_alloc_slab(njs_mp_t *mp, njs_uint_t min_pages)
{
#if !(NJS_MP_USE_MMAP)
    void              *raw;
#endif
    size_t            size;
    u_char            *base;
    njs_uint_t        i, nslabs;
    njs_mp_slab_t     *slab;
    njs_mp_hlink_t    *link;
    njs_mp_segment_t  *seg;

    if (mp->free_slabs != NULL) {
        link = mp->free_slabs;
        njs_mp_hlist_remove(link);
        slab = njs_container_of(link, njs_mp_slab_t, link);
        slab->seg->free_slabs--;
        return slab;
    }

    if (mp->tiny_mask != (uint8_t) ((1U << NJS_MP_TINY_SLABS) - 1)) {
        for (i = 0; i < NJS_MP_TINY_SLABS; i++) {
            if (mp->tiny[i] == NULL) {
                if (i == 0 && min_pages > njs_mp_tiny_pages[0]) {
                    continue;
                }

                return njs_mp_alloc_tiny_slab(mp, i,
                                              njs_max(min_pages,
                                                      njs_mp_tiny_pages[i]));
            }
        }
    }

    if (mp->segments != NULL) {
        seg = njs_container_of(mp->segments, njs_mp_segment_t, link);

        if (seg->carved < seg->nslabs) {
            slab = (njs_mp_slab_t *)
                       (seg->base
                        + ((size_t) seg->carved << NJS_MP_SLAB_SHIFT));
            seg->carved++;

            njs_mp_init_slab(slab, seg, (u_char *) slab + NJS_MP_SLAB_DATA_OFF,
                             NJS_MP_SLAB_PAGES, 1, 0);

            mp->total_size += NJS_MP_SLAB_SIZE;
            mp->nblocks++;

            return slab;
        }
    }

    nslabs = mp->next_seg_slabs;
    size = (size_t) nslabs << NJS_MP_SLAB_SHIFT;

    seg = njs_malloc(sizeof(njs_mp_segment_t));
    if (njs_slow_path(seg == NULL)) {
        return NULL;
    }

#if (NJS_MP_USE_MMAP)
    base = njs_mp_seg_mmap(size);
    if (njs_slow_path(base == NULL)) {
        njs_free(seg);
        return NULL;
    }
#else
    raw = njs_malloc(size + NJS_MP_SLAB_SIZE);
    if (njs_slow_path(raw == NULL)) {
        njs_free(seg);
        return NULL;
    }

    base = njs_align_ptr(raw, NJS_MP_SLAB_SIZE);
    seg->raw = raw;
#endif

    if (mp->next_seg_slabs < NJS_MP_SEG_MAX_SLABS) {
        mp->next_seg_slabs *= 2;
    }

    seg->base = base;
    seg->nslabs = (uint16_t) nslabs;
    seg->carved = 1;
    seg->free_slabs = 0;

    njs_mp_hlist_push(&mp->segments, &seg->link);

    slab = (njs_mp_slab_t *) base;
    njs_mp_init_slab(slab, seg, base + NJS_MP_SLAB_DATA_OFF,
                     NJS_MP_SLAB_PAGES, 1, 0);

    mp->total_size += NJS_MP_SLAB_SIZE;
    mp->nblocks++;

    return slab;
}


static void
njs_mp_free_span(njs_mp_t *mp, njs_mp_slab_t *slab, njs_uint_t idx,
    njs_uint_t npages)
{
    njs_uint_t     len, plen, nlen, kind;
    njs_mp_page_t  *prev, *phead, *next;

    len = npages;

    if (idx > 0) {
        prev = &slab->pages[idx - 1];
        kind = njs_mp_page_kind(prev);

        if (kind == NJS_MP_PAGE_FREE_HEAD || kind == NJS_MP_PAGE_FREE_TAIL) {
            plen = prev->span_pages;
            phead = &slab->pages[idx - plen];

            njs_mp_free_span_remove(mp, phead);

            /* Clear interior boundary markers so future merges stay exact. */
            njs_mp_page_set_ks(prev, NJS_MP_PAGE_FREE_CONT, 0);
            njs_mp_page_set_ks(&slab->pages[idx], NJS_MP_PAGE_FREE_CONT, 0);

            idx -= plen;
            len += plen;
        }
    }

    if (idx + len < slab->npages) {
        next = &slab->pages[idx + len];

        if (njs_mp_page_kind(next) == NJS_MP_PAGE_FREE_HEAD) {
            nlen = next->span_pages;

            njs_mp_free_span_remove(mp, next);

            njs_mp_page_set_ks(next, NJS_MP_PAGE_FREE_CONT, 0);

            len += nlen;
        }
    }

    slab->used_pages -= (uint16_t) npages;

    if (njs_slow_path(slab->used_pages == 0)) {
        njs_assert(idx == 0 && len == slab->npages);
        njs_mp_release_slab(mp, slab);
        return;
    }

    njs_mp_free_span_push(mp, slab, idx, len);
}


static void
njs_mp_release_slab(njs_mp_t *mp, njs_mp_slab_t *slab)
{
    njs_uint_t        i;
    njs_mp_slab_t     *s;
    njs_mp_segment_t  *seg;

    if (slab->tier == 0) {
        i = slab->tiny_idx;

        mp->tiny[i] = NULL;
        mp->tiny_start[i] = 0;
        mp->tiny_size[i] = 0;
        mp->tiny_mask &= (uint8_t) ~(1U << i);

        if (i == 0) {
            mp->tiny0 = NULL;
            mp->tiny0_start = 0;
            mp->tiny0_size = 0;

        } else {
            njs_mp_update_tiny_bounds(mp);
        }

        mp->total_size -= (size_t) slab->npages * NJS_MP_PAGE_SIZE;
        mp->nblocks--;

        njs_free(slab);
        return;
    }

    seg = slab->seg;
    seg->free_slabs++;

    njs_mp_hlist_push(&mp->free_slabs, &slab->link);

    if (seg->free_slabs == seg->carved) {
        for (i = 0; i < seg->carved; i++) {
            s = (njs_mp_slab_t *)
                    (seg->base + ((size_t) i << NJS_MP_SLAB_SHIFT));
            njs_mp_hlist_remove(&s->link);
        }

        njs_mp_hlist_remove(&seg->link);

        mp->total_size -= (size_t) seg->carved * NJS_MP_SLAB_SIZE;
        mp->nblocks -= seg->carved;

        njs_mp_seg_free(seg);
    }
}

#endif


static void *
njs_mp_alloc_huge(njs_mp_t *mp, size_t alignment, size_t size)
{
    u_char         *p;
    size_t         aligned_size;
    uint8_t        discrete;
    njs_mp_huge_t  *huge;

    /* Leave room for alignment rounding and embedded descriptor on 32-bit. */
    if (njs_slow_path(size > UINT32_MAX - sizeof(njs_mp_huge_t)
                             - sizeof(uintptr_t)))
    {
        return NULL;
    }

    if (size == 0) {
        size = 1;
    }

#if (NJS_64BIT)
    /*
     * On 64-bit platforms malloc() is 16-byte aligned for size >= 16; small
     * requests (possible under NJS_DEBUG_MEMORY) need memalign when
     * size < alignment (C17 DR445 / jemalloc / OpenBSD).
     */
    discrete = (alignment > NJS_MP_SLAB_ALIGN || size < alignment);
#else
    discrete = (alignment > sizeof(void *));
#endif

#if (NJS_HAVE_ADDRESS_SANITIZER || NJS_DEBUG_MEMORY)
    /* Keep sanitizer redzone immediately adjacent to the user payload. */
    discrete = 1;
#endif

    if (discrete) {
        huge = njs_malloc(sizeof(njs_mp_huge_t));
        if (njs_slow_path(huge == NULL)) {
            return NULL;
        }

#if (NJS_64BIT)
        if (alignment <= NJS_MP_SLAB_ALIGN && size >= alignment) {
            p = njs_malloc(size);

        } else {
            p = njs_memalign(njs_max(alignment, sizeof(void *)), size);
        }
#else
        if (alignment <= sizeof(void *)) {
            p = njs_malloc(size);

        } else {
            p = njs_memalign(njs_max(alignment, sizeof(void *)), size);
        }
#endif

        if (njs_slow_path(p == NULL)) {
            njs_free(huge);
            return NULL;
        }

    } else {
        aligned_size = njs_align_size(size, sizeof(uintptr_t));

        p = njs_malloc(aligned_size + sizeof(njs_mp_huge_t));
        if (njs_slow_path(p == NULL)) {
            return NULL;
        }

        huge = (njs_mp_huge_t *) (p + aligned_size);
    }

    huge->next = NULL;
    huge->start = p;
    huge->size = (uint32_t) size;
    huge->discrete = discrete;

    if (njs_slow_path(njs_mp_huge_insert(mp, huge) != NJS_OK)) {
        if (discrete) {
            njs_free(huge);
        }

        njs_free(p);
        return NULL;
    }

    mp->total_size += size;
    mp->nblocks++;

    return p;
}


static njs_int_t
njs_mp_huge_rehash(njs_mp_t *mp, uint32_t new_nbuckets)
{
    uint32_t       i, mask, b;
    njs_mp_huge_t  *huge, *next, **buckets;

    buckets = njs_zalloc(new_nbuckets * sizeof(njs_mp_huge_t *));
    if (njs_slow_path(buckets == NULL)) {
        return NJS_ERROR;
    }

    mask = new_nbuckets - 1;

    if (mp->huge_buckets != NULL) {
        for (i = 0; i < mp->huge_nbuckets; i++) {
            for (huge = mp->huge_buckets[i]; huge != NULL; huge = next) {
                next = huge->next;
                b = njs_mp_huge_bucket(huge->start, mask);
                huge->next = buckets[b];
                buckets[b] = huge;
            }
        }

        njs_free(mp->huge_buckets);

    } else {
        for (i = 0; i < mp->nhuge; i++) {
            huge = mp->huge_inline[i];
            b = njs_mp_huge_bucket(huge->start, mask);
            huge->next = buckets[b];
            buckets[b] = huge;
        }
    }

    mp->huge_buckets = buckets;
    mp->huge_nbuckets = new_nbuckets;

    return NJS_OK;
}


static njs_int_t
njs_mp_huge_insert(njs_mp_t *mp, njs_mp_huge_t *huge)
{
    uint32_t   b;
    uintptr_t  addr;

    addr = (uintptr_t) huge->start;

    if (mp->huge_buckets == NULL) {
        if (mp->nhuge < NJS_MP_HUGE_INLINE) {
            mp->huge_inline[mp->nhuge++] = huge;

            if (mp->nhuge == 1) {
                mp->huge_min = addr;
                mp->huge_max = addr;

            } else {
                if (addr < mp->huge_min) {
                    mp->huge_min = addr;
                }

                if (addr > mp->huge_max) {
                    mp->huge_max = addr;
                }
            }

            return NJS_OK;
        }

        if (njs_slow_path(njs_mp_huge_rehash(mp, NJS_MP_HUGE_MIN_BUCKETS)
                          != NJS_OK))
        {
            return NJS_ERROR;
        }

    } else if (mp->nhuge >= mp->huge_nbuckets
               && mp->huge_nbuckets < NJS_MP_MAX_HUGE_BUCKETS)
    {
        if (njs_slow_path(njs_mp_huge_rehash(mp, mp->huge_nbuckets * 2)
                          != NJS_OK))
        {
            return NJS_ERROR;
        }
    }

    b = njs_mp_huge_bucket(huge->start, mp->huge_nbuckets - 1);
    huge->next = mp->huge_buckets[b];
    mp->huge_buckets[b] = huge;
    mp->nhuge++;

    if (mp->nhuge == 1) {
        mp->huge_min = addr;
        mp->huge_max = addr;

    } else {
        if (addr < mp->huge_min) {
            mp->huge_min = addr;
        }

        if (addr > mp->huge_max) {
            mp->huge_max = addr;
        }
    }

    return NJS_OK;
}


static njs_bool_t
njs_mp_free_huge(njs_mp_t *mp, void *p)
{
    uint32_t       i, b;
    uintptr_t      addr;
    njs_mp_huge_t  *huge, **pp;

    addr = (uintptr_t) p;

    if (addr < mp->huge_min || addr > mp->huge_max) {
        return 0;
    }

    if (mp->huge_buckets == NULL) {
        for (i = 0; i < mp->nhuge; i++) {
            huge = mp->huge_inline[i];

            if (huge->start == p) {
                mp->nhuge--;
                mp->huge_inline[i] = mp->huge_inline[mp->nhuge];

                mp->total_size -= huge->size;
                mp->nblocks--;

                if (huge->discrete) {
                    njs_free(huge);
                }

                njs_free(p);
                return 1;
            }
        }

        return 0;
    }

    b = njs_mp_huge_bucket(p, mp->huge_nbuckets - 1);
    pp = &mp->huge_buckets[b];

    while (*pp != NULL) {
        huge = *pp;

        if (huge->start == p) {
            *pp = huge->next;
            mp->nhuge--;

            mp->total_size -= huge->size;
            mp->nblocks--;

            if (huge->discrete) {
                njs_free(huge);
            }

            njs_free(p);
            return 1;
        }

        pp = &huge->next;
    }

    return 0;
}


njs_mp_cleanup_t *
njs_mp_cleanup_add(njs_mp_t *mp, size_t size)
{
    njs_mp_cleanup_t  *c;

    c = njs_mp_alloc(mp, sizeof(njs_mp_cleanup_t));
    if (njs_slow_path(c == NULL)) {
        return NULL;
    }

    if (size) {
        c->data = njs_mp_alloc(mp, size);
        if (njs_slow_path(c->data == NULL)) {
            return NULL;
        }

    } else {
        c->data = NULL;
    }

    c->handler = NULL;
    c->next = mp->cleanup;

    mp->cleanup = c;

    njs_debug_alloc("mp add cleanup: @%p\n", c);

    return c;
}


#if (NJS_DEBUG && !(NJS_DEBUG_MEMORY))

static njs_bool_t
njs_mp_debug_has_slab(njs_mp_t *mp, njs_mp_slab_t *slab)
{
    uintptr_t         addr, base, end;
    njs_mp_hlink_t    *link;
    njs_mp_segment_t  *seg;

    addr = (uintptr_t) slab;

    for (link = mp->segments; link != NULL; link = link->next) {
        seg = njs_container_of(link, njs_mp_segment_t, link);
        base = (uintptr_t) seg->base;
        end = base + ((size_t) seg->carved << NJS_MP_SLAB_SHIFT);

        if (addr >= base && addr < end) {
            return (slab->magic == NJS_MP_SLAB_MAGIC && slab->used_pages != 0);
        }
    }

    return 0;
}

#endif


void
njs_mp_free(njs_mp_t *mp, void *p)
{
    njs_debug_alloc("mp free: @%p\n", p);

    if (njs_slow_path(p == NULL)) {
        return;
    }

#if !(NJS_DEBUG_MEMORY)
    {
        u_char                    *base;
        size_t                    offset;
        uint32_t                  bit, map;
        uintptr_t                 addr;
        njs_uint_t                page_idx, kind, slot, idx;
        njs_mp_page_t             *page;
        njs_mp_slab_t             *slab;
        const njs_mp_slot_info_t  *info;

        addr = (uintptr_t) p;

        if (addr - mp->tiny0_start < mp->tiny0_size) {
            slab = mp->tiny0;
            goto slab_free;
        }

        if (njs_slow_path(addr - mp->tiny_lo < mp->tiny_span)) {
            for (idx = 1; idx < NJS_MP_TINY_SLABS; idx++) {
                if (addr - mp->tiny_start[idx] < mp->tiny_size[idx]) {
                    slab = mp->tiny[idx];
                    goto slab_free;
                }
            }
        }

        if (njs_slow_path(mp->nhuge != 0)) {
            if (njs_mp_free_huge(mp, p)) {
                return;
            }
        }

        slab = (njs_mp_slab_t *) (addr & ~(uintptr_t) NJS_MP_SLAB_MASK);

#if (NJS_DEBUG)
        njs_assert_msg(njs_mp_debug_has_slab(mp, slab),
                       "freed pointer is out of mp: %p\n", p);
#endif

    slab_free:

        njs_assert_msg((u_char *) p >= slab->data,
                       "freed pointer points to slab header: %p\n", p);

        page_idx = (njs_uint_t)
                       ((size_t) ((u_char *) p - slab->data)
                        >> NJS_MP_PAGE_SHIFT);

        njs_assert_msg(page_idx < slab->npages,
                       "freed pointer is out of slab bounds: %p\n", p);

        page = &slab->pages[page_idx];
        kind = njs_mp_page_kind(page);

        if (njs_fast_path(kind == NJS_MP_PAGE_SMALL
                          || kind == NJS_MP_PAGE_SMALL_CONT))
        {
            if (kind == NJS_MP_PAGE_SMALL_CONT) {
                page -= page->span_pages;
            }

            slot = njs_mp_page_slot(page);
            info = &njs_mp_slot_info[slot];
            base = njs_mp_page_addr(slab, page);
            offset = (size_t) ((u_char *) p - base);
            idx = (njs_uint_t) ((offset * info->inv_mul) >> 16);

#if (NJS_DEBUG)
            njs_assert_msg(idx < info->max_chunks
                           && offset == (size_t) idx * info->chunk_size,
                           "freed pointer points to wrong chunk: %p\n", p);
#endif

            bit = 1U << idx;
            map = page->free_map;

#if (NJS_DEBUG)
            njs_assert_msg((map & bit) == 0,
                           "freed pointer points to already free chunk: %p\n",
                           p);
            njs_mp_free_junk(p, info->chunk_size);
#endif

            page->free_map = map | bit;

            if (njs_slow_path(map == 0)) {
                njs_mp_hlist_push(&mp->slots[slot], &page->link);
            }

            if (njs_slow_path((map | bit) == info->full_mask)) {
                njs_mp_hlist_remove(&page->link);
                njs_mp_free_span(mp, slab, page->number, info->span_pages);
            }

            return;
        }

        if (njs_fast_path(kind == NJS_MP_PAGE_SPAN)) {
            njs_assert_msg(((size_t) ((u_char *) p - slab->data)
                            & NJS_MP_PAGE_MASK) == 0,
                           "invalid pointer to span: %p\n", p);

            njs_mp_free_junk(p, (size_t) page->span_pages * NJS_MP_PAGE_SIZE);

            njs_mp_free_span(mp, slab, page->number, page->span_pages);

            return;
        }

        njs_assert_msg(0, "freed pointer points to already free page: %p\n", p);
    }

#else

    if (njs_mp_free_huge(mp, p)) {
        return;
    }

    njs_assert_msg(0, "freed pointer is out of mp: %p\n", p);

#endif
}
