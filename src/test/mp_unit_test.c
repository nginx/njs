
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
 * This releases and reuses whole pages and whole clusters.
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
    size_t              alignment, size;
    njs_mp_t            *mp;
    njs_uint_t          i, n;
    njs_mp_test_item_t  items[128];

    mp = njs_mp_test_create();
    if (mp == NULL) {
        return NJS_ERROR;
    }

    n = 0;

    /*
     * The alignment starts at a pointer size: an allocation that does not
     * fit a page is served by njs_memalign(), which does not accept less,
     * and with --debug-memory=YES that is every allocation.
     */

    for (alignment = sizeof(void *); alignment <= 4096; alignment *= 2) {
        for (size = 1; size <= 1024; size *= 4) {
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

    /* njs_mp_free() must tolerate NULL. */
    njs_mp_free(mp, NULL);

    return njs_mp_test_done(mp);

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
    if (njs_mp_test_edges(1025) != NJS_OK) {
        goto failed;
    }

    stage = "alignment";
    if (njs_mp_test_align() != NJS_OK) {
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

    stage = "large blocks";
    if (njs_mp_test_blocks(n, 513, 640, NJS_MP_TEST_RANDOM) != NJS_OK) {
        goto failed;
    }

    stage = "mixed blocks";
    if (njs_mp_test_blocks(n, 1, 2048, NJS_MP_TEST_RANDOM) != NJS_OK) {
        goto failed;
    }

    stage = "churn";
    if (njs_mp_test_churn(n / 4, n, 1024) != NJS_OK) {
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
