
/*
 * Copyright (C) Dmitry Volyntsev
 * Copyright (C) NGINX, Inc.
 */


#include <njs_main.h>


typedef struct {
    uintptr_t   start;
    size_t      size;
    u_char      tag;
} njs_mp_test_item_t;


typedef enum {
    NJS_MP_TEST_FORWARD = 0,
    NJS_MP_TEST_REVERSE,
    NJS_MP_TEST_RANDOM,
} njs_mp_test_order_t;


static uint32_t
njs_mp_test_rand(uint32_t *state)
{
    uint32_t  n;

    n = *state;
    n ^= n << 13;
    n ^= n >> 17;
    n ^= n << 5;

    *state = n;

    return *state;
}


static int njs_cdecl
njs_mp_test_item_cmp(const void *one, const void *two, void *ctx)
{
    const njs_mp_test_item_t  *first, *second;

    first = one;
    second = two;

    if (first->start < second->start) {
        return -1;
    }

    if (first->start == second->start) {
        return 0;
    }

    return 1;
}


static njs_int_t
njs_mp_test_fill(njs_mp_test_item_t *items, njs_uint_t i, u_char *p,
    size_t size)
{
    if (p == NULL) {
        njs_printf("mp test: allocation of %uz failed\n", size);
        return NJS_ERROR;
    }

    items[i].start = (uintptr_t) p;
    items[i].size = size;
    items[i].tag = (u_char) (i + 1);

    njs_memset(p, items[i].tag, size);

    return NJS_OK;
}


static njs_int_t
njs_mp_test_verify(njs_mp_test_item_t *items, njs_uint_t i)
{
    size_t  n;
    u_char  *p;

    p = (u_char *) items[i].start;

    for (n = 0; n < items[i].size; n++) {
        if (p[n] != items[i].tag) {
            njs_printf("mp test: block %uz of %uz is corrupted at %uz\n",
                       (size_t) i, items[i].size, (size_t) n);
            return NJS_ERROR;
        }
    }

    return NJS_OK;
}


/* Verify that no two live allocations overlap. */

static njs_int_t
njs_mp_test_disjoint(njs_mp_test_item_t *items, njs_uint_t n)
{
    njs_uint_t          i;
    njs_mp_test_item_t  *sorted;

    sorted = malloc(n * sizeof(njs_mp_test_item_t));
    if (sorted == NULL) {
        return NJS_ERROR;
    }

    memcpy(sorted, items, n * sizeof(njs_mp_test_item_t));

    njs_qsort(sorted, n, sizeof(njs_mp_test_item_t), njs_mp_test_item_cmp,
              NULL);

    for (i = 1; i < n; i++) {
        if (sorted[i - 1].size
            > sorted[i].start - sorted[i - 1].start)
        {
            njs_printf("mp test: blocks %p:%uz and %p:%uz overlap\n",
                       (void *) sorted[i - 1].start, sorted[i - 1].size,
                       (void *) sorted[i].start, sorted[i].size);
            free(sorted);
            return NJS_ERROR;
        }
    }

    free(sorted);

    return NJS_OK;
}


static njs_int_t
njs_mp_test_verify_all(njs_mp_test_item_t *items, njs_uint_t n)
{
    njs_uint_t  i;

    if (njs_mp_test_disjoint(items, n) != NJS_OK) {
        return NJS_ERROR;
    }

    for (i = 0; i < n; i++) {
        if (njs_mp_test_verify(items, i) != NJS_OK) {
            return NJS_ERROR;
        }
    }

    return NJS_OK;
}


static void
njs_mp_test_shuffle(njs_mp_test_item_t *items, njs_uint_t n, uint32_t *state)
{
    njs_uint_t          i, j;
    njs_mp_test_item_t  tmp;

    for (i = n - 1; i > 0; i--) {
        j = njs_mp_test_rand(state) % (i + 1);
        tmp = items[i]; items[i] = items[j]; items[j] = tmp;
    }
}


static njs_mp_t *
njs_mp_test_create(void)
{
    njs_mp_t  *mp;

    mp = njs_mp_create();
    if (mp == NULL) {
        njs_printf("mp test: njs_mp_create() failed\n");
    }

    return mp;
}


static njs_int_t
njs_mp_test_done(njs_mp_t *mp)
{
    njs_int_t  ret;

    ret = NJS_OK;

    if (!njs_mp_is_empty(mp)) {
        njs_printf("mp test: pool is not empty\n");
        ret = NJS_ERROR;
    }

    njs_mp_destroy(mp);

    return ret;
}


/*
 * Allocate n blocks of a random size out of [min, max], check that they
 * do not overlap and are not corrupted, then free them in the given
 * order.
 */

static njs_int_t
njs_mp_test_blocks(njs_uint_t n, size_t min, size_t max,
    njs_mp_test_order_t order)
{
    size_t              size;
    uint32_t            state;
    njs_mp_t            *mp;
    njs_uint_t          i;
    njs_mp_stat_t       stat;
    njs_mp_test_item_t  *items;

    mp = njs_mp_test_create();
    if (mp == NULL) {
        return NJS_ERROR;
    }

    items = malloc(n * sizeof(njs_mp_test_item_t));
    if (items == NULL) {
        njs_mp_destroy(mp);
        return NJS_ERROR;
    }

    state = 0x5A5A5A5A;

    for (i = 0; i < n; i++) {
        size = min + njs_mp_test_rand(&state) % (max - min + 1);

        if (njs_mp_test_fill(items, i, njs_mp_alloc(mp, size), size)
            != NJS_OK)
        {
            goto failed;
        }
    }

    if (njs_mp_test_disjoint(items, n) != NJS_OK) {
        goto failed;
    }

    njs_mp_stat(mp, &stat);

    if (stat.nblocks == 0 || stat.size == 0) {
        njs_printf("mp test: njs_mp_stat() reports an empty pool\n");
        goto failed;
    }

    switch (order) {
    case NJS_MP_TEST_REVERSE:
        for (i = 0; i < n / 2; i++) {
            njs_mp_test_item_t  tmp;

            tmp = items[i];
            items[i] = items[n - 1 - i];
            items[n - 1 - i] = tmp;
        }

        break;

    case NJS_MP_TEST_RANDOM:
        njs_mp_test_shuffle(items, n, &state);
        break;

    default:
        break;
    }

    for (i = 0; i < n; i++) {
        if (njs_mp_test_verify(items, i) != NJS_OK) {
            goto failed;
        }

        njs_mp_free(mp, (void *) items[i].start);
    }

    free(items);

    return njs_mp_test_done(mp);

failed:

    free(items);
    njs_mp_destroy(mp);

    return NJS_ERROR;
}


/*
 * Keep n blocks live and repeatedly free and reallocate a random one.
 * This releases and reuses whole pages and whole slabs.
 */

static njs_int_t
njs_mp_test_churn(njs_uint_t n, njs_uint_t iters, size_t max)
{
    size_t              size;
    uint32_t            state;
    njs_mp_t            *mp;
    njs_uint_t          i, j;
    njs_mp_test_item_t  *items;

    mp = njs_mp_test_create();
    if (mp == NULL) {
        return NJS_ERROR;
    }

    items = malloc(n * sizeof(njs_mp_test_item_t));
    if (items == NULL) {
        njs_mp_destroy(mp);
        return NJS_ERROR;
    }

    state = 0xA5A5A5A5;

    for (i = 0; i < n; i++) {
        size = 1 + njs_mp_test_rand(&state) % max;

        if (njs_mp_test_fill(items, i, njs_mp_alloc(mp, size), size)
            != NJS_OK)
        {
            goto failed;
        }
    }

    for (i = 0; i < iters; i++) {
        j = njs_mp_test_rand(&state) % n;

        if (njs_mp_test_verify(items, j) != NJS_OK) {
            goto failed;
        }

        njs_mp_free(mp, (void *) items[j].start);

        size = 1 + njs_mp_test_rand(&state) % max;

        if (njs_mp_test_fill(items, j, njs_mp_alloc(mp, size), size)
            != NJS_OK)
        {
            goto failed;
        }

        if ((i & 1023) == 1023
            && njs_mp_test_verify_all(items, n) != NJS_OK)
        {
            njs_printf("mp test: churn failed at iteration %uz, seed 0x%08x\n",
                       (size_t) i, state);
            goto failed;
        }
    }

    if (njs_mp_test_verify_all(items, n) != NJS_OK) {
        goto failed;
    }

    for (i = 0; i < n; i++) {
        if (njs_mp_test_verify(items, i) != NJS_OK) {
            goto failed;
        }

        njs_mp_free(mp, (void *) items[i].start);
    }

    free(items);

    return njs_mp_test_done(mp);

failed:

    free(items);
    njs_mp_destroy(mp);

    return NJS_ERROR;
}


/* One allocation of every size around the chunk and page edges. */

static njs_int_t
njs_mp_test_edges(size_t max)
{
    size_t              size;
    njs_mp_t            *mp;
    njs_uint_t          i, n;
    njs_mp_test_item_t  *items;

    mp = njs_mp_test_create();
    if (mp == NULL) {
        return NJS_ERROR;
    }

    items = malloc(max * sizeof(njs_mp_test_item_t));
    if (items == NULL) {
        njs_mp_destroy(mp);
        return NJS_ERROR;
    }

    n = 0;

    for (size = 1; size <= max; size++) {
        if (njs_mp_test_fill(items, n, njs_mp_alloc(mp, size), size)
            != NJS_OK)
        {
            goto failed;
        }

        n++;
    }

    if (njs_mp_test_disjoint(items, n) != NJS_OK) {
        goto failed;
    }

    for (i = 0; i < n; i++) {
        if (njs_mp_test_verify(items, i) != NJS_OK) {
            goto failed;
        }

        njs_mp_free(mp, (void *) items[i].start);
    }

    free(items);

    return njs_mp_test_done(mp);

failed:

    free(items);
    njs_mp_destroy(mp);

    return NJS_ERROR;
}


static njs_int_t
njs_mp_test_align(void)
{
    void                *p;
    size_t              alignment, size;
    njs_mp_t            *mp;
    njs_uint_t          i, n;
    njs_mp_test_item_t  items[160];

    mp = njs_mp_test_create();
    if (mp == NULL) {
        return NJS_ERROR;
    }

    if (njs_mp_align(mp, 0, 16) != NULL
        || njs_mp_align(mp, 3, 16) != NULL
        || njs_mp_align(mp, 24, 16) != NULL)
    {
        njs_printf("mp test: non-power-of-two alignment accepted\n");
        goto failed;
    }

    if (njs_mp_alloc(mp, UINT32_MAX) != NULL
        || njs_mp_alloc(mp, UINT32_MAX - 1) != NULL
        || njs_mp_align(mp, 64, UINT32_MAX) != NULL)
    {
        njs_printf("mp test: >= UINT32_MAX allocation accepted\n");
        goto failed;
    }

    n = 0;

    for (alignment = 1; alignment <= 8192; alignment *= 2) {
        for (size = 1; size <= 20000; size *= 7) {
            if (n >= njs_nitems(items)) {
                njs_printf("mp test: too many align cases\n");
                goto failed;
            }

            if (njs_mp_test_fill(items, n, njs_mp_align(mp, alignment, size),
                                 size)
                != NJS_OK)
            {
                goto failed;
            }

            if (((uintptr_t) items[n].start & (alignment - 1)) != 0) {
                njs_printf("mp test: %p is not aligned to %uz\n",
                           (void *) items[n].start, alignment);
                goto failed;
            }

            n++;
        }
    }

    if (njs_mp_test_disjoint(items, n) != NJS_OK) {
        goto failed;
    }

    for (i = 0; i < n; i++) {
        if (njs_mp_test_verify(items, i) != NJS_OK) {
            goto failed;
        }

        njs_mp_free(mp, (void *) items[i].start);
    }

    /* Zero-sized small and aligned-huge allocations plus NULL free. */
    p = njs_mp_alloc(mp, 0);
    if (p == NULL) {
        njs_printf("mp test: njs_mp_alloc(0) failed\n");
        goto failed;
    }

    njs_mp_free(mp, p);

    p = njs_mp_align(mp, 32, 0);
    if (p == NULL || ((uintptr_t) p & 31) != 0) {
        njs_printf("mp test: njs_mp_align(32, 0) failed\n");
        goto failed;
    }

    njs_mp_free(mp, p);
    njs_mp_free(mp, NULL);

    return njs_mp_test_done(mp);

failed:

    njs_mp_destroy(mp);

    return NJS_ERROR;
}


static njs_int_t
njs_mp_test_check_pattern(const void *ptr, size_t size, u_char tag)
{
    size_t        n;
    const u_char  *p;

    p = ptr;

    for (n = 0; n < size; n++) {
        if (p[n] != tag) {
            njs_printf("mp test: block of %uz corrupted at %uz\n", size, n);
            return NJS_ERROR;
        }
    }

    return NJS_OK;
}


/*
 * Exercise right-only, left-only, and sandwich span coalescing, exact-fit
 * FREE_TAIL clearing while the right neighbor is freed, multi-slab segment
 * caching/release, and full pool drain and reuse.
 */

static njs_int_t
njs_mp_test_coalesce(void)
{
    void           *p[64], *big, *rspan;
    njs_mp_t       *mp;
    njs_uint_t     round, i;
    njs_mp_stat_t  stat0, stat1;

    mp = njs_mp_test_create();
    if (mp == NULL) {
        return NJS_ERROR;
    }

    for (round = 0; round < 3; round++) {
        /* 64 * 4 KiB = 256 KiB: fills Tier 0 (138 KiB) plus 2 Tier 1 slabs. */
        for (i = 0; i < 64; i++) {
            p[i] = njs_mp_alloc(mp, 4096);
            if (p[i] == NULL) {
                njs_printf("mp test: coalesce alloc failed\n");
                goto failed;
            }

            njs_memset(p[i], (u_char) (i + 1), 4096);
        }

        njs_mp_stat(mp, &stat0);

        /* Right-only merge: free p[16], then p[15] merges with right p[16]. */
        if (njs_mp_test_check_pattern(p[16], 4096, 17) != NJS_OK
            || njs_mp_test_check_pattern(p[15], 4096, 16) != NJS_OK)
        {
            goto failed;
        }

        njs_mp_free(mp, p[16]);
        njs_mp_free(mp, p[15]);

        rspan = njs_mp_alloc(mp, 8192);
        if (rspan == NULL) {
            njs_printf("mp test: right-coalesced 8 KiB alloc failed\n");
            goto failed;
        }

        njs_memset(rspan, 0xCC, 8192);

        /* Sandwich + left merge on p[10..13] -> exact-fit 16 KiB reuse. */
        for (i = 10; i <= 13; i++) {
            if (njs_mp_test_check_pattern(p[i], 4096, (u_char) (i + 1))
                != NJS_OK)
            {
                goto failed;
            }
        }

        njs_mp_free(mp, p[10]);
        njs_mp_free(mp, p[12]);
        njs_mp_free(mp, p[11]);
        njs_mp_free(mp, p[13]);

        big = njs_mp_alloc(mp, 16384);
        if (big == NULL) {
            njs_printf("mp test: coalesced 16 KiB alloc failed\n");
            goto failed;
        }

        njs_memset(big, 0xEE, 16384);

        njs_mp_stat(mp, &stat1);

#if !(NJS_DEBUG_MEMORY)
        if (stat1.nblocks > stat0.nblocks) {
            njs_printf("mp test: coalesced spans grew nblocks %uz -> %uz\n",
                       stat0.nblocks, stat1.nblocks);
            goto failed;
        }
#endif

        /*
         * Discriminate exact-fit FREE_TAIL clearing: free right neighbor p[14]
         * while big is still live; stale FREE_TAIL on big's tail would merge
         * into live big and corrupt the pool.
         */
        if (njs_mp_test_check_pattern(p[14], 4096, 15) != NJS_OK) {
            goto failed;
        }

        njs_mp_free(mp, p[14]);

        if (njs_mp_test_check_pattern(big, 16384, 0xEE) != NJS_OK
            || njs_mp_test_check_pattern(rspan, 8192, 0xCC) != NJS_OK)
        {
            goto failed;
        }

        /* Free an entire second Tier 1 slab (p[48..63]) to test free_slabs. */
        for (i = 48; i < 64; i++) {
            if (njs_mp_test_check_pattern(p[i], 4096, (u_char) (i + 1))
                != NJS_OK)
            {
                goto failed;
            }

            njs_mp_free(mp, p[i]);
        }

        /* Reallocate > 64 KiB so mp->free_slabs reuse path is exercised. */
        for (i = 48; i < 64; i++) {
            p[i] = njs_mp_alloc(mp, 4096);
            if (p[i] == NULL) {
                njs_printf("mp test: free_slabs reuse alloc failed\n");
                goto failed;
            }

            njs_memset(p[i], (u_char) (i + 1), 4096);
        }

        for (i = 48; i < 64; i++) {
            if (njs_mp_test_check_pattern(p[i], 4096, (u_char) (i + 1))
                != NJS_OK)
            {
                goto failed;
            }

            njs_mp_free(mp, p[i]);
        }

        njs_mp_free(mp, big);
        njs_mp_free(mp, rspan);

        for (i = 0; i < 48; i++) {
            if ((i >= 10 && i <= 14) || i == 15 || i == 16) {
                continue;
            }

            if (njs_mp_test_check_pattern(p[i], 4096, (u_char) (i + 1))
                != NJS_OK)
            {
                goto failed;
            }

            njs_mp_free(mp, p[i]);
        }

        njs_mp_stat(mp, &stat1);

        if (!njs_mp_is_empty(mp) || stat1.size != 0 || stat1.nblocks != 0) {
            njs_printf("mp test: pool not empty after coalesce round %uz\n",
                       (size_t) round);
            goto failed;
        }
    }

    return njs_mp_test_done(mp);

failed:

    njs_mp_destroy(mp);

    return NJS_ERROR;
}


/*
 * Exercise Tier 2 inline storage (1..4 blocks with swap-with-last removal),
 * promotion to the huge hash table with rehashes (32 -> 64 -> 128 -> 256),
 * drain-and-refill of the hash table, 4 KiB-aligned huge blocks, and
 * non-empty njs_mp_destroy() across all tiers.
 */

static njs_int_t
njs_mp_test_huge(void)
{
    void                *inl[4];
    size_t              size;
    uint32_t            state;
    njs_mp_t            *mp;
    njs_uint_t          i, round, n;
    njs_mp_test_item_t  *items;

    /* 1. Tier 2 inline free (middle, head, tail) without hash promotion. */
    mp = njs_mp_test_create();
    if (mp == NULL) {
        return NJS_ERROR;
    }

    for (i = 0; i < 4; i++) {
        inl[i] = njs_mp_alloc(mp, 20000 + i * 1024);
        if (inl[i] == NULL) {
            njs_mp_destroy(mp);
            return NJS_ERROR;
        }

        njs_memset(inl[i], (u_char) (0x20 + i), 20000 + i * 1024);
    }

    njs_mp_free(mp, inl[1]);
    njs_mp_free(mp, inl[0]);
    njs_mp_free(mp, inl[3]);

    if (njs_mp_test_check_pattern(inl[2], 22048, 0x22) != NJS_OK) {
        njs_mp_destroy(mp);
        return NJS_ERROR;
    }

    njs_mp_free(mp, inl[2]);

    if (njs_mp_test_done(mp) != NJS_OK) {
        return NJS_ERROR;
    }

    /* 2. Non-empty destroy with Tier 0 + Tier 2 inline blocks. */
    mp = njs_mp_test_create();
    if (mp == NULL) {
        return NJS_ERROR;
    }

    if (njs_mp_alloc(mp, 64) == NULL
        || njs_mp_alloc(mp, 24576) == NULL
        || njs_mp_align(mp, 4096, 20480) == NULL)
    {
        njs_mp_destroy(mp);
        return NJS_ERROR;
    }

    njs_mp_destroy(mp);

    /* 3. Hash promotion, rehashes, drain + refill, and 4 KiB-aligned blocks. */
    n = 400;

    mp = njs_mp_test_create();
    if (mp == NULL) {
        return NJS_ERROR;
    }

    items = malloc(n * sizeof(njs_mp_test_item_t));
    if (items == NULL) {
        njs_mp_destroy(mp);
        return NJS_ERROR;
    }

    state = 0x13579BDF;

    for (round = 0; round < 2; round++) {
        for (i = 0; i < n; i++) {
            if ((i & 3) == 0) {
                size = 16385 + (njs_mp_test_rand(&state) % 32768);
                if (njs_mp_test_fill(items, i, njs_mp_align(mp, 4096, size),
                                     size)
                    != NJS_OK)
                {
                    goto failed;
                }

            } else if ((i & 1) == 0) {
                size = 16385 + (njs_mp_test_rand(&state) % 32768);
                if (njs_mp_test_fill(items, i, njs_mp_alloc(mp, size), size)
                    != NJS_OK)
                {
                    goto failed;
                }

            } else {
                size = 1 + (njs_mp_test_rand(&state) % 16384);
                if (njs_mp_test_fill(items, i, njs_mp_alloc(mp, size), size)
                    != NJS_OK)
                {
                    goto failed;
                }
            }
        }

        if (njs_mp_test_verify_all(items, n) != NJS_OK) {
            goto failed;
        }

        njs_mp_test_shuffle(items, n, &state);

        for (i = 0; i < n; i++) {
            if (njs_mp_test_verify(items, i) != NJS_OK) {
                goto failed;
            }

            njs_mp_free(mp, (void *) items[i].start);
        }

        if (!njs_mp_is_empty(mp)) {
            njs_printf("mp test: pool not empty after huge round %uz\n",
                       (size_t) round);
            goto failed;
        }
    }

    /* Non-empty destroy with live Tier 0, Tier 1, and Tier 2 hash blocks. */
    for (i = 0; i < 24; i++) {
        if (njs_mp_alloc(mp, 8192) == NULL
            || njs_mp_alloc(mp, 20000) == NULL
            || njs_mp_align(mp, 2048, 20000) == NULL)
        {
            goto failed;
        }
    }

    free(items);
    njs_mp_destroy(mp);

    return NJS_OK;

failed:

    free(items);
    njs_mp_destroy(mp);

    return NJS_ERROR;
}


typedef struct {
    njs_uint_t  *order;
    njs_uint_t  *count;
    njs_uint_t  id;
} njs_mp_cleanup_ctx_t;


static void
njs_mp_test_cleanup_cb(void *data)
{
    njs_mp_cleanup_ctx_t  *ctx;

    ctx = data;
    ctx->order[(*ctx->count)++] = ctx->id;
}


/*
 * Exercise njs_mp_zalloc(), njs_mp_zalign(), njs_mp_cleanup_add() LIFO order,
 * tiny[1]-first allocation, and Tier 0 <-> Tier 1 medium-slot transitions.
 */

static njs_int_t
njs_mp_test_api_and_tiers(void)
{
    void                  *p, *t1, *med[8], *tier1[48];
    u_char                *z;
    size_t                i, j, sz;
    njs_mp_t              *mp;
    njs_uint_t            order[3], count;
    njs_mp_stat_t         stat;
    njs_mp_cleanup_t      *cln;
    njs_mp_cleanup_ctx_t  ctx0, *ctx1;

    static const size_t  zsizes[] = { 24, 64, 300, 640, 2048, 20000 };
    static const size_t  msizes[] = { 520, 640, 700, 768, 816, 896, 1100,
                                      1280 };

    mp = njs_mp_test_create();
    if (mp == NULL) {
        return NJS_ERROR;
    }

    /* tiny[1]-first: first allocation > 8 KiB while tiny[0] is still NULL. */
    t1 = njs_mp_alloc(mp, 10240);
    if (t1 == NULL) {
        goto failed;
    }

    njs_memset(t1, 0xA1, 10240);

    /* Allocate small/medium while Tier 1 is inactive, then promote & drain. */
    for (i = 0; i < njs_nitems(msizes); i++) {
        med[i] = njs_mp_alloc(mp, msizes[i]);
        if (med[i] == NULL) {
            goto failed;
        }

        njs_memset(med[i], (u_char) (0x40 + i), msizes[i]);
    }

    for (i = 0; i < 48; i++) {
        tier1[i] = njs_mp_alloc(mp, 4096);
        if (tier1[i] == NULL) {
            goto failed;
        }

        njs_memset(tier1[i], (u_char) (0x70 + i), 4096);
    }

    /* Dirty + free + njs_mp_zalloc() / njs_mp_zalign() must zero memory. */
    for (i = 0; i < njs_nitems(zsizes); i++) {
        sz = zsizes[i];
        p = njs_mp_alloc(mp, sz);
        if (p == NULL) {
            goto failed;
        }

        njs_memset(p, 0xFF, sz);
        njs_mp_free(mp, p);

        z = njs_mp_zalloc(mp, sz);
        if (z == NULL) {
            goto failed;
        }

        for (j = 0; j < sz; j++) {
            if (z[j] != 0) {
                njs_printf("mp test: njs_mp_zalloc(%uz) not zero at %uz\n",
                           sz, j);
                goto failed;
            }
        }

        njs_mp_free(mp, z);

        z = njs_mp_zalign(mp, 64, sz);
        if (z == NULL || ((uintptr_t) z & 63) != 0) {
            njs_printf("mp test: njs_mp_zalign(64, %uz) failed\n", sz);
            goto failed;
        }

        for (j = 0; j < sz; j++) {
            if (z[j] != 0) {
                njs_printf("mp test: njs_mp_zalign(%uz) not zero at %uz\n",
                           sz, j);
                goto failed;
            }
        }

        njs_mp_free(mp, z);
    }

    /* Verify and free all blocks across Tier 0 and Tier 1. */
    if (njs_mp_test_check_pattern(t1, 10240, 0xA1) != NJS_OK) {
        goto failed;
    }

    njs_mp_free(mp, t1);

    for (i = 0; i < njs_nitems(msizes); i++) {
        if (njs_mp_test_check_pattern(med[i], msizes[i], (u_char) (0x40 + i))
            != NJS_OK)
        {
            goto failed;
        }

        njs_mp_free(mp, med[i]);
    }

    for (i = 0; i < 48; i++) {
        if (njs_mp_test_check_pattern(tier1[i], 4096, (u_char) (0x70 + i))
            != NJS_OK)
        {
            goto failed;
        }

        njs_mp_free(mp, tier1[i]);
    }

    njs_mp_stat(mp, &stat);
    if (stat.page_size != 512 || stat.cluster_size != 65536
        || stat.size != 0 || stat.nblocks != 0 || !njs_mp_is_empty(mp))
    {
        njs_printf("mp test: unexpected njs_mp_stat() after drain\n");
        goto failed;
    }

    /* njs_mp_cleanup_add(): size == 0, size > 0, NULL handler, LIFO order. */
    count = 0;

    cln = njs_mp_cleanup_add(mp, 0);
    if (cln == NULL) {
        goto failed;
    }

    ctx0.order = order;
    ctx0.count = &count;
    ctx0.id = 1;
    cln->data = &ctx0;
    cln->handler = njs_mp_test_cleanup_cb;

    cln = njs_mp_cleanup_add(mp, 0);
    if (cln == NULL) {
        goto failed;
    }

    cln = njs_mp_cleanup_add(mp, sizeof(njs_mp_cleanup_ctx_t));
    if (cln == NULL || cln->data == NULL) {
        goto failed;
    }

    ctx1 = cln->data;
    ctx1->order = order;
    ctx1->count = &count;
    ctx1->id = 2;
    cln->handler = njs_mp_test_cleanup_cb;

    njs_mp_destroy(mp);

    if (count != 2 || order[0] != 2 || order[1] != 1) {
        njs_printf("mp test: cleanup LIFO order mismatch\n");
        return NJS_ERROR;
    }

    return NJS_OK;

failed:

    njs_mp_destroy(mp);

    return NJS_ERROR;
}


static njs_int_t
njs_mp_unit_test(njs_uint_t n)
{
    const char  *stage;

    njs_printf("mp unit test started: %l blocks\n", (long) n);

    stage = "edges";
    if (njs_mp_test_edges(2049) != NJS_OK) {
        goto failed;
    }

    stage = "span edges";
    if (njs_mp_test_blocks(512, 16000, 17000, NJS_MP_TEST_RANDOM) != NJS_OK) {
        goto failed;
    }

    stage = "alignment";
    if (njs_mp_test_align() != NJS_OK) {
        goto failed;
    }

    stage = "coalesce";
    if (njs_mp_test_coalesce() != NJS_OK) {
        goto failed;
    }

    stage = "huge";
    if (njs_mp_test_huge() != NJS_OK) {
        goto failed;
    }

    stage = "api and tiers";
    if (njs_mp_test_api_and_tiers() != NJS_OK) {
        goto failed;
    }

    stage = "chunks forward";
    if (njs_mp_test_blocks(n, 1, 256, NJS_MP_TEST_FORWARD) != NJS_OK) {
        goto failed;
    }

    stage = "chunks reverse";
    if (njs_mp_test_blocks(n, 1, 256, NJS_MP_TEST_REVERSE) != NJS_OK) {
        goto failed;
    }

    stage = "chunks random";
    if (njs_mp_test_blocks(n, 1, 256, NJS_MP_TEST_RANDOM) != NJS_OK) {
        goto failed;
    }

    stage = "medium slots";
    if (njs_mp_test_blocks(n, 513, 1280, NJS_MP_TEST_RANDOM) != NJS_OK) {
        goto failed;
    }

    stage = "mixed spans";
    if (njs_mp_test_blocks(n, 1, 16384, NJS_MP_TEST_RANDOM) != NJS_OK) {
        goto failed;
    }

    stage = "churn small";
    if (njs_mp_test_churn(n / 4, n, 1280) != NJS_OK) {
        goto failed;
    }

    stage = "churn mixed";
    if (njs_mp_test_churn(n / 8, n, 24576) != NJS_OK) {
        goto failed;
    }

    njs_printf("mp unit test passed\n");

    return NJS_OK;

failed:

    njs_printf("mp test failed: %s\n", stage);

    return NJS_ERROR;
}


int
main(void)
{
    return njs_mp_unit_test(4000) != NJS_OK;
}
