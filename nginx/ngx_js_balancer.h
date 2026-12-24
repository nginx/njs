/*
 * Copyright (C) Dmitry Volyntsev
 * Copyright (C) F5, Inc.
 */


#ifndef _NGX_JS_BALANCER_H_INCLUDED_
#define _NGX_JS_BALANCER_H_INCLUDED_


#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_event_connect.h>


#define NGX_JS_BALANCER_DELEGATE     0
#define NGX_JS_BALANCER_SELECT_PEER  1
#define NGX_JS_BALANCER_CUSTOM_ADDR  2
#define NGX_JS_BALANCER_REJECT       3

#define NGX_JS_BALANCER_MAX_TRIES    1024


typedef struct {
    void        *peer;
    ngx_str_t    name;
    ngx_str_t    server;
    ngx_str_t    sid;
    ngx_int_t    weight;
    ngx_int_t    effective_weight;
    ngx_uint_t   conns;
    ngx_uint_t   max_conns;
    ngx_uint_t   fails;
    ngx_uint_t   group;
    ngx_uint_t   group_index;
    ngx_uint_t   index;
    unsigned     backup:1;
    unsigned     down:1;
    unsigned     available:1;
    unsigned     tried:1;
    unsigned     excluded:1;
} ngx_js_balancer_peer_t;


struct ngx_js_balancer_s {
    void                    *data;
    ngx_log_t               *log;
    ngx_pool_t              *pool;

    ngx_uint_t               attempt;
    ngx_uint_t               tries;
    ngx_uint_t               max_tries;
    ngx_uint_t               total_tries;

    ngx_uint_t               last_state;
    ngx_uint_t               last_status;
    ngx_str_t                last_peer;

    ngx_js_balancer_peer_t  *peers;
    ngx_uint_t               npeers;
    uintptr_t               *primary_excl;
    uintptr_t               *backup_excl;

    ngx_int_t              (*snapshot_peers)(ngx_js_balancer_t *bal);
    ngx_int_t              (*recreate_request)(void *data);

    ngx_uint_t               action;
    ngx_uint_t               selected_index;
    in_port_t                override_port;
    ngx_str_t                host;
    ngx_str_t               *addr_text;
    socklen_t                socklen;
    struct sockaddr         *sockaddr;
    ngx_addr_t              *local;
    ngx_uint_t               more_tries;
    ngx_int_t                reject_status;

    unsigned                 peers_ready:1;
    unsigned                 has_excl:1;
    unsigned                 has_host:1;
    unsigned                 has_local:1;
    unsigned                 has_more_tries:1;
    unsigned                 custom_reject_status:1;

    void                    *handle;
    njs_opaque_value_t       js_balancer;
    njs_opaque_value_t       js_peers;

#if (NJS_HAVE_QUICKJS)
    ngx_qjs_owner_t         *owner;
    JSValue                  qjs_balancer;
    JSValue                  qjs_peers;
#endif
};


ngx_int_t ngx_js_balancer_init(ngx_js_balancer_t *bal, ngx_pool_t *pool,
    ngx_log_t *log, void *data);
ngx_int_t ngx_js_balancer_call_finish(ngx_js_ctx_t *ctx,
    ngx_js_balancer_t *bal, ngx_str_t *fname, ngx_log_t *log, ngx_int_t rc,
    njs_int_t pending);
ngx_int_t ngx_js_balancer_ensure_peers(ngx_js_balancer_t *bal);
void ngx_js_balancer_exclude_peer(ngx_js_balancer_t *bal,
    ngx_js_balancer_peer_t *peer);
ngx_int_t ngx_js_balancer_select_peer(ngx_js_balancer_t *bal,
    ngx_js_balancer_peer_t *peer, ngx_int_t port, ngx_uint_t has_port,
    ngx_str_t *host, ngx_uint_t has_host, ngx_str_t *err);
ngx_int_t ngx_js_balancer_set_addr(ngx_js_balancer_t *bal, ngx_str_t *addr,
    ngx_str_t *host, ngx_uint_t has_host, ngx_str_t *err);
ngx_int_t ngx_js_balancer_set_more_tries(ngx_js_balancer_t *bal,
    ngx_int_t count, ngx_str_t *err);
ngx_int_t ngx_js_balancer_set_bind(ngx_js_balancer_t *bal, ngx_str_t *addr,
    ngx_str_t *err);
ngx_int_t ngx_js_balancer_reject(ngx_js_balancer_t *bal, ngx_int_t status,
    ngx_uint_t has_status, ngx_str_t *err);
ngx_int_t ngx_js_balancer_recreate_request(ngx_js_balancer_t *bal,
    ngx_str_t *err);
ngx_int_t ngx_js_balancer_apply_port(ngx_pool_t *pool,
    ngx_peer_connection_t *pc, in_port_t port);

uintptr_t *ngx_js_balancer_bitmap_alloc(ngx_pool_t *pool, ngx_uint_t nbits);
void ngx_js_balancer_bitmap_copy_or(uintptr_t *dst, uintptr_t *a,
    uintptr_t *b, ngx_uint_t nbits);


static ngx_inline ngx_uint_t
ngx_js_balancer_bitmap_words(ngx_uint_t nbits)
{
    return (nbits + (8 * sizeof(uintptr_t) - 1)) / (8 * sizeof(uintptr_t));
}


static ngx_inline ngx_uint_t
ngx_js_balancer_bitmap_get(uintptr_t *map, ngx_uint_t bit)
{
    uintptr_t   m;
    ngx_uint_t  n;

    if (map == NULL) {
        return 0;
    }

    n = bit / (8 * sizeof(uintptr_t));
    m = (uintptr_t) 1 << (bit % (8 * sizeof(uintptr_t)));

    return (map[n] & m) != 0;
}


static ngx_inline void
ngx_js_balancer_bitmap_set(uintptr_t *map, ngx_uint_t bit)
{
    uintptr_t   m;
    ngx_uint_t  n;

    if (map == NULL) {
        return;
    }

    n = bit / (8 * sizeof(uintptr_t));
    m = (uintptr_t) 1 << (bit % (8 * sizeof(uintptr_t)));

    map[n] |= m;
}


njs_int_t ngx_js_balancer_register(njs_vm_t *vm);
njs_int_t ngx_js_balancer_make(njs_vm_t *vm, ngx_js_ctx_t *ctx,
    njs_value_t *retval);
void ngx_js_balancer_finish(ngx_js_balancer_t *bal);

#if (NJS_HAVE_QUICKJS)
ngx_int_t ngx_qjs_balancer_register(JSContext *cx);
JSValue ngx_qjs_balancer_make(JSContext *cx, ngx_js_ctx_t *ctx);
void ngx_qjs_balancer_finish(JSContext *cx, ngx_js_balancer_t *bal);
#endif


#endif /* _NGX_JS_BALANCER_H_INCLUDED_ */
