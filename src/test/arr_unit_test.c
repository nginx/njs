
/*
 * Copyright (C) NGINX, Inc.
 */


#include <njs_main.h>


#define ARR_ITEMS  1000


#define arr_test(expr)                                                        \
    do {                                                                      \
        if (!(expr)) {                                                        \
            njs_printf("arr unit test failed at line %d: %s\n", __LINE__,     \
                       #expr);                                                \
            return NJS_ERROR;                                                 \
        }                                                                     \
    } while (0)


typedef struct {
    uint64_t  value[2];
} arr_item_t;


static njs_int_t
arr_unit_test(njs_mp_t *mp)
{
    void        *start;
    njs_arr_t   *arr, local;
    njs_uint_t  i;
    arr_item_t  *item;

    arr = njs_arr_create(mp, 1, sizeof(arr_item_t));
    arr_test(arr != NULL);

    for (i = 0; i < ARR_ITEMS; i++) {
        item = njs_arr_add(arr);
        arr_test(item != NULL);

        item->value[0] = i;
        item->value[1] = ~i;
    }

    for (i = 0; i < ARR_ITEMS; i++) {
        item = njs_arr_item(arr, i);
        arr_test(item->value[0] == i && item->value[1] == ~i);
    }

    start = arr->start;

    arr_test(njs_arr_add_multiple(arr, 0x10000001) == NULL);
    arr_test(njs_arr_add_multiple(arr, UINT32_MAX) == NULL);
    arr_test(njs_arr_add_multiple(arr, (njs_uint_t) -1) == NULL);

    arr_test(arr->start == start && arr->items == ARR_ITEMS);

    item = njs_arr_last(arr);
    arr_test(item->value[0] == ARR_ITEMS - 1);

    njs_arr_destroy(arr);

    i = (njs_uint_t) -1 / sizeof(arr_item_t) + 2;

    arr_test(njs_arr_create(mp, i, sizeof(arr_item_t)) == NULL);
    arr_test(njs_arr_init(mp, &local, NULL, i, sizeof(arr_item_t)) == NULL);

    return NJS_OK;
}


int
main(void)
{
    njs_mp_t   *mp;
    njs_int_t  ret;

    mp = njs_mp_create(4096, 128, 1024, 32);
    if (mp == NULL) {
        return 1;
    }

    ret = arr_unit_test(mp);

    njs_mp_destroy(mp);

    if (ret != NJS_OK) {
        return 1;
    }

    njs_printf("arr unit test passed\n");

    return 0;
}
