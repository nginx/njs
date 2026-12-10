/*
 * Copyright (C) Dmitry Volyntsev
 * Copyright (C) F5, Inc.
 */


#include "ngx_js.h"


#if (NJS_HAVE_QUICKJS)

enum {
    NGX_QJS_PEER_INDEX = 0,
    NGX_QJS_PEER_NAME,
    NGX_QJS_PEER_SERVER,
    NGX_QJS_PEER_SID,
    NGX_QJS_PEER_BACKUP,
    NGX_QJS_PEER_WEIGHT,
    NGX_QJS_PEER_EFFECTIVE_WEIGHT,
    NGX_QJS_PEER_CONNS,
    NGX_QJS_PEER_MAX_CONNS,
    NGX_QJS_PEER_FAILS,
    NGX_QJS_PEER_DOWN,
    NGX_QJS_PEER_AVAILABLE,
    NGX_QJS_PEER_TRIED,
};


typedef struct {
    ngx_js_opaque_t          opaque;
    ngx_js_balancer_peer_t  *peer;
} ngx_qjs_balancer_peer_t;


static ngx_js_balancer_t *ngx_qjs_balancer_get(JSContext *cx,
    JSValueConst this_val);
static ngx_qjs_balancer_peer_t *ngx_qjs_balancer_peer_get(JSContext *cx,
    JSValueConst this_val, ngx_js_balancer_t **bal_out);

static JSValue ngx_qjs_balancer_peers_get(JSContext *cx, JSValueConst this_val);
static JSValue ngx_qjs_balancer_attempt_get(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_balancer_tries_get(JSContext *cx, JSValueConst this_val);
static JSValue ngx_qjs_balancer_last_failure_get(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_balancer_exclude(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv);
static JSValue ngx_qjs_balancer_select(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv);
static JSValue ngx_qjs_balancer_set_addr(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv);
static JSValue ngx_qjs_balancer_set_more_tries(JSContext *cx,
    JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue ngx_qjs_balancer_bind(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv);
static JSValue ngx_qjs_balancer_reject(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv);
static JSValue ngx_qjs_balancer_recreate_request(JSContext *cx,
    JSValueConst this_val, int argc, JSValueConst *argv);

static JSValue ngx_qjs_balancer_peer_prop(JSContext *cx, JSValueConst this_val,
    int magic);
static JSValue ngx_qjs_balancer_peer_skip(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv);

static ngx_int_t ngx_qjs_balancer_parse_opts(JSContext *cx, ngx_pool_t *pool,
    JSValueConst opts, ngx_uint_t allow_port, ngx_int_t *port,
    ngx_str_t *host, ngx_uint_t *has_host);


static const JSCFunctionListEntry  ngx_qjs_ext_balancer[] = {
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "Balancer",
                       JS_PROP_CONFIGURABLE),
    JS_CGETSET_DEF("attempt", ngx_qjs_balancer_attempt_get, NULL),
    JS_CFUNC_DEF("bind", 1, ngx_qjs_balancer_bind),
    JS_CFUNC_DEF("exclude", 1, ngx_qjs_balancer_exclude),
    JS_CGETSET_DEF("lastFailure", ngx_qjs_balancer_last_failure_get, NULL),
    JS_CGETSET_DEF("peers", ngx_qjs_balancer_peers_get, NULL),
    JS_CFUNC_DEF("recreateRequest", 0, ngx_qjs_balancer_recreate_request),
    JS_CFUNC_DEF("reject", 1, ngx_qjs_balancer_reject),
    JS_CFUNC_DEF("select", 2, ngx_qjs_balancer_select),
    JS_CFUNC_DEF("setAddr", 2, ngx_qjs_balancer_set_addr),
    JS_CFUNC_DEF("setMoreTries", 1, ngx_qjs_balancer_set_more_tries),
    JS_CGETSET_DEF("tries", ngx_qjs_balancer_tries_get, NULL),
};


static const JSCFunctionListEntry  ngx_qjs_ext_balancer_peer[] = {
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "BalancerPeer",
                       JS_PROP_CONFIGURABLE),
    JS_CGETSET_MAGIC_DEF("available", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_AVAILABLE),
    JS_CGETSET_MAGIC_DEF("backup", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_BACKUP),
    JS_CGETSET_MAGIC_DEF("conns", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_CONNS),
    JS_CGETSET_MAGIC_DEF("down", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_DOWN),
    JS_CGETSET_MAGIC_DEF("effectiveWeight", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_EFFECTIVE_WEIGHT),
    JS_CGETSET_MAGIC_DEF("fails", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_FAILS),
    JS_CGETSET_MAGIC_DEF("index", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_INDEX),
    JS_CGETSET_MAGIC_DEF("maxConns", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_MAX_CONNS),
    JS_CGETSET_MAGIC_DEF("name", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_NAME),
    JS_CGETSET_MAGIC_DEF("server", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_SERVER),
    JS_CGETSET_MAGIC_DEF("sid", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_SID),
    JS_CFUNC_DEF("skip", 0, ngx_qjs_balancer_peer_skip),
    JS_CGETSET_MAGIC_DEF("tried", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_TRIED),
    JS_CGETSET_MAGIC_DEF("weight", ngx_qjs_balancer_peer_prop, NULL,
                         NGX_QJS_PEER_WEIGHT),
};


static JSClassDef  ngx_qjs_balancer_class = {
    "Balancer",
    .finalizer = ngx_qjs_opaque_finalizer,
};


static JSClassDef  ngx_qjs_balancer_peer_class = {
    "BalancerPeer",
    .finalizer = ngx_qjs_opaque_finalizer,
};

#endif


ngx_int_t
ngx_js_balancer_init(ngx_js_balancer_t *bal, ngx_pool_t *pool, ngx_log_t *log,
    void *data)
{
    ngx_memzero(bal, sizeof(ngx_js_balancer_t));

    bal->pool = pool;
    bal->log = log;
    bal->data = data;

#if (NJS_HAVE_QUICKJS)
    bal->qjs_balancer = JS_UNDEFINED;
    bal->qjs_peers = JS_UNDEFINED;
#endif

    return NGX_OK;
}


ngx_int_t
ngx_js_balancer_ensure_peers(ngx_js_balancer_t *bal)
{
    if (bal->peers_ready) {
        return NGX_OK;
    }

    if (bal->snapshot_peers(bal) != NGX_OK) {
        return NGX_ERROR;
    }

    bal->peers_ready = 1;

    return NGX_OK;
}


void
ngx_js_balancer_exclude_peer(ngx_js_balancer_t *bal,
    ngx_js_balancer_peer_t *peer)
{
    uintptr_t  *excl;

    excl = peer->backup ? bal->backup_excl : bal->primary_excl;

    ngx_js_balancer_bitmap_set(excl, peer->group_index);
    peer->excluded = 1;
    peer->available = 0;
    bal->has_excl = 1;
}


ngx_int_t
ngx_js_balancer_select_peer(ngx_js_balancer_t *bal,
    ngx_js_balancer_peer_t *peer, ngx_int_t port, ngx_str_t *host,
    ngx_uint_t has_host, ngx_str_t *err)
{
    if (port != -1 && (port < 1 || port > 65535)) {
        ngx_str_set(err, "\"port\" must be between 1 and 65535");
        return NGX_DECLINED;
    }

    bal->action = NGX_JS_BALANCER_SELECT_PEER;
    bal->selected_index = peer->index;
    bal->override_port = (port != -1) ? (in_port_t) port : 0;

    if (has_host) {
        bal->host = *host;
        bal->has_host = 1;

    } else {
        ngx_str_null(&bal->host);
        bal->has_host = 0;
    }

    return NGX_OK;
}


ngx_int_t
ngx_js_balancer_set_addr(ngx_js_balancer_t *bal, ngx_str_t *addr,
    ngx_str_t *host, ngx_uint_t has_host, ngx_str_t *err)
{
    ngx_url_t  u;

    if (addr->len == 0) {
        ngx_str_set(err, "\"addr\" is empty");
        return NGX_DECLINED;
    }

    ngx_memzero(&u, sizeof(ngx_url_t));

    u.url.data = ngx_pnalloc(bal->pool, addr->len);
    if (u.url.data == NULL) {
        return NGX_ERROR;
    }

    ngx_memcpy(u.url.data, addr->data, addr->len);
    u.url.len = addr->len;
    u.no_resolve = 1;

    if (ngx_parse_url(bal->pool, &u) != NGX_OK) {
        if (u.err != NULL) {
            err->data = (u_char *) u.err;
            err->len = ngx_strlen(u.err);

        } else {
            ngx_str_set(err, "invalid address");
        }

        return NGX_DECLINED;
    }

    if (u.no_port && u.family != AF_UNIX) {
        ngx_str_set(err, "no port in address");
        return NGX_DECLINED;
    }

    if (u.addrs == NULL || u.addrs[0].sockaddr == NULL) {
        ngx_str_set(err, "domain names are not allowed in setAddr()");
        return NGX_DECLINED;
    }

    bal->action = NGX_JS_BALANCER_CUSTOM_ADDR;
    bal->sockaddr = u.addrs[0].sockaddr;
    bal->socklen = u.addrs[0].socklen;
    bal->addr_text = &u.addrs[0].name;

    if (has_host) {
        bal->host = *host;
        bal->has_host = 1;

    } else {
        ngx_str_null(&bal->host);
        bal->has_host = 0;
    }

    return NGX_OK;
}


ngx_int_t
ngx_js_balancer_set_more_tries(ngx_js_balancer_t *bal, ngx_int_t count,
    ngx_str_t *err)
{
    ngx_uint_t  rem, total;

    if (count < 0) {
        ngx_str_set(err, "\"count\" must be a non-negative integer");
        return NGX_DECLINED;
    }

    total = bal->total_tries + bal->tries - 1;

    if (bal->max_tries && total + (ngx_uint_t) count > bal->max_tries) {
        rem = (total < bal->max_tries) ? (bal->max_tries - total) : 0;
        count = (ngx_int_t) rem;
    }

    bal->more_tries = (ngx_uint_t) count;
    bal->has_more_tries = 1;

    return NGX_OK;
}


ngx_int_t
ngx_js_balancer_set_bind(ngx_js_balancer_t *bal, ngx_str_t *addr,
    ngx_str_t *err)
{
    ngx_int_t    rc;
    ngx_addr_t  *local;

    if (addr->len == 0) {
        bal->local = NULL;
        return NGX_OK;
    }

    local = ngx_palloc(bal->pool, sizeof(ngx_addr_t) + addr->len);
    if (local == NULL) {
        return NGX_ERROR;
    }

    rc = ngx_parse_addr_port(bal->pool, local, addr->data, addr->len);
    if (rc == NGX_ERROR) {
        return NGX_ERROR;
    }

    if (rc != NGX_OK) {
        ngx_str_set(err, "invalid local address");
        return NGX_DECLINED;
    }

    local->name.len = addr->len;
    local->name.data = (u_char *) (local + 1);
    ngx_memcpy(local->name.data, addr->data, addr->len);

    bal->local = local;

    return NGX_OK;
}


ngx_int_t
ngx_js_balancer_reject(ngx_js_balancer_t *bal, ngx_int_t status,
    ngx_uint_t has_status, ngx_str_t *err)
{
    if (!has_status) {
        bal->action = NGX_JS_BALANCER_REJECT;
        bal->reject_status = NGX_BUSY;
        return NGX_OK;
    }

    if (status < 300 || status > 599) {
        ngx_str_set(err, "\"status\" must be between 300 and 599");
        return NGX_DECLINED;
    }

    bal->action = NGX_JS_BALANCER_REJECT;

#if (NJS_HAVE_NGX_BALANCER_STATUS_CODE)
    bal->reject_status = status;
#else
    if (status != 502) {
        ngx_log_error(NGX_LOG_WARN, bal->log, 0,
                      "js_balancer: custom reject status %i is not supported "
                      "by this nginx build, falling back to 502", status);
    }

    bal->reject_status = NGX_BUSY;
#endif

    return NGX_OK;
}


ngx_int_t
ngx_js_balancer_recreate_request(ngx_js_balancer_t *bal, ngx_str_t *err)
{
    if (bal->recreate_request == NULL) {
        ngx_str_set(err, "recreateRequest() is only supported in http");
        return NGX_DECLINED;
    }

    if (bal->recreate_request(bal->data) != NGX_OK) {
        return NGX_ERROR;
    }

    return NGX_OK;
}


ngx_int_t
ngx_js_balancer_apply_port(ngx_pool_t *pool, ngx_peer_connection_t *pc,
    in_port_t port)
{
    u_char           *p;
    size_t            len;
    ngx_str_t        *name;
    struct sockaddr  *sa;

    if (pc->sockaddr->sa_family == AF_UNIX) {
        return NGX_OK;
    }

    sa = ngx_palloc(pool, pc->socklen);
    if (sa == NULL) {
        return NGX_ERROR;
    }

    ngx_memcpy(sa, pc->sockaddr, pc->socklen);
    ngx_inet_set_port(sa, port);

    name = ngx_palloc(pool, sizeof(ngx_str_t) + NGX_SOCKADDR_STRLEN);
    if (name == NULL) {
        return NGX_ERROR;
    }

    p = (u_char *) (name + 1);
    len = ngx_sock_ntop(sa, pc->socklen, p, NGX_SOCKADDR_STRLEN, 1);

    name->data = p;
    name->len = len;

    pc->sockaddr = sa;
    pc->name = name;

    return NGX_OK;
}


uintptr_t *
ngx_js_balancer_bitmap_alloc(ngx_pool_t *pool, ngx_uint_t nbits)
{
    ngx_uint_t  words;

    if (nbits == 0) {
        return NULL;
    }

    words = ngx_js_balancer_bitmap_words(nbits);

    return ngx_pcalloc(pool, words * sizeof(uintptr_t));
}


void
ngx_js_balancer_bitmap_copy_or(uintptr_t *dst, uintptr_t *a, uintptr_t *b,
    ngx_uint_t nbits)
{
    ngx_uint_t  i, words;

    words = ngx_js_balancer_bitmap_words(nbits);

    for (i = 0; i < words; i++) {
        dst[i] = (a != NULL ? a[i] : 0) | (b != NULL ? b[i] : 0);
    }
}


#if (NJS_HAVE_QUICKJS)

ngx_int_t
ngx_qjs_balancer_register(JSContext *cx)
{
    JSValue     proto;
    JSRuntime  *rt;

    rt = JS_GetRuntime(cx);

    if (!JS_IsRegisteredClass(rt, NGX_QJS_CLASS_ID_BALANCER)) {
        if (JS_NewClass(rt, NGX_QJS_CLASS_ID_BALANCER,
                        &ngx_qjs_balancer_class) < 0)
        {
            return NGX_ERROR;
        }

        if (JS_NewClass(rt, NGX_QJS_CLASS_ID_BALANCER_PEER,
                        &ngx_qjs_balancer_peer_class) < 0)
        {
            return NGX_ERROR;
        }
    }

    proto = JS_GetClassProto(cx, NGX_QJS_CLASS_ID_BALANCER);
    if (JS_IsObject(proto)) {
        JS_FreeValue(cx, proto);
        return NGX_OK;
    }

    JS_FreeValue(cx, proto);

    proto = JS_NewObject(cx);
    if (JS_IsException(proto)) {
        return NGX_ERROR;
    }

    JS_SetPropertyFunctionList(cx, proto, ngx_qjs_ext_balancer,
                               njs_nitems(ngx_qjs_ext_balancer));
    JS_SetClassProto(cx, NGX_QJS_CLASS_ID_BALANCER, proto);

    proto = JS_NewObject(cx);
    if (JS_IsException(proto)) {
        return NGX_ERROR;
    }

    JS_SetPropertyFunctionList(cx, proto, ngx_qjs_ext_balancer_peer,
                               njs_nitems(ngx_qjs_ext_balancer_peer));
    JS_SetClassProto(cx, NGX_QJS_CLASS_ID_BALANCER_PEER, proto);

    return NGX_OK;
}


JSValue
ngx_qjs_balancer_make(JSContext *cx, ngx_js_ctx_t *ctx)
{
    JSValue             obj;
    ngx_js_opaque_t    *opaque;
    ngx_js_balancer_t  *bal;

    if (ctx == NULL || ctx->balancer == NULL) {
        return JS_UNDEFINED;
    }

    bal = ctx->balancer;

    if (!JS_IsUndefined(bal->qjs_balancer)) {
        return JS_DupValue(cx, bal->qjs_balancer);
    }

    obj = JS_NewObjectClass(cx, NGX_QJS_CLASS_ID_BALANCER);
    if (JS_IsException(obj)) {
        return JS_EXCEPTION;
    }

    opaque = ngx_qjs_opaque_alloc(cx, sizeof(ngx_js_opaque_t), bal, NULL);
    if (opaque == NULL) {
        JS_FreeValue(cx, obj);
        return JS_EXCEPTION;
    }

    JS_SetOpaque(obj, opaque);

    bal->owner = opaque->owner;
    bal->qjs_balancer = JS_DupValue(cx, obj);

    return obj;
}


void
ngx_qjs_balancer_finish(JSContext *cx, ngx_js_balancer_t *bal)
{
    if (bal->owner != NULL) {
        bal->owner->alive = 0;
        bal->owner = NULL;
    }

    if (cx != NULL) {
        JS_FreeValue(cx, bal->qjs_peers);
        JS_FreeValue(cx, bal->qjs_balancer);
    }

    bal->qjs_peers = JS_UNDEFINED;
    bal->qjs_balancer = JS_UNDEFINED;
}


static ngx_js_balancer_t *
ngx_qjs_balancer_get(JSContext *cx, JSValueConst this_val)
{
    ngx_js_opaque_t  *opaque;

    opaque = ngx_qjs_opaque_get(cx, this_val, NGX_QJS_CLASS_ID_BALANCER);
    if (opaque == NULL) {
        return NULL;
    }

    return opaque->external;
}


static ngx_qjs_balancer_peer_t *
ngx_qjs_balancer_peer_get(JSContext *cx, JSValueConst this_val,
    ngx_js_balancer_t **bal_out)
{
    ngx_js_opaque_t          *opaque;
    ngx_qjs_balancer_peer_t  *p;

    opaque = ngx_qjs_opaque_get(cx, this_val, NGX_QJS_CLASS_ID_BALANCER_PEER);
    if (opaque == NULL) {
        return NULL;
    }

    p = (ngx_qjs_balancer_peer_t *) opaque;

    if (bal_out != NULL) {
        *bal_out = opaque->external;
    }

    return p;
}


static JSValue
ngx_qjs_balancer_peers_get(JSContext *cx, JSValueConst this_val)
{
    JSValue                   arr, item;
    ngx_uint_t                i;
    ngx_js_balancer_t        *bal;
    ngx_qjs_balancer_peer_t  *p;

    bal = ngx_qjs_balancer_get(cx, this_val);
    if (bal == NULL) {
        return JS_EXCEPTION;
    }

    if (!JS_IsUndefined(bal->qjs_peers)) {
        return JS_DupValue(cx, bal->qjs_peers);
    }

    if (ngx_js_balancer_ensure_peers(bal) != NGX_OK) {
        return JS_ThrowOutOfMemory(cx);
    }

    arr = JS_NewArray(cx);
    if (JS_IsException(arr)) {
        return JS_EXCEPTION;
    }

    for (i = 0; i < bal->npeers; i++) {
        item = JS_NewObjectClass(cx, NGX_QJS_CLASS_ID_BALANCER_PEER);
        if (JS_IsException(item)) {
            JS_FreeValue(cx, arr);
            return JS_EXCEPTION;
        }

        p = (ngx_qjs_balancer_peer_t *) ngx_qjs_opaque_alloc(cx,
                                                sizeof(ngx_qjs_balancer_peer_t),
                                                bal, bal->owner);
        if (p == NULL) {
            JS_FreeValue(cx, item);
            JS_FreeValue(cx, arr);
            return JS_EXCEPTION;
        }

        p->peer = &bal->peers[i];
        JS_SetOpaque(item, p);

        if (JS_DefinePropertyValueUint32(cx, arr, i, item, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(cx, arr);
            return JS_EXCEPTION;
        }
    }

    bal->qjs_peers = JS_DupValue(cx, arr);

    return arr;
}


static JSValue
ngx_qjs_balancer_attempt_get(JSContext *cx, JSValueConst this_val)
{
    ngx_js_balancer_t  *bal;

    bal = ngx_qjs_balancer_get(cx, this_val);
    if (bal == NULL) {
        return JS_EXCEPTION;
    }

    return JS_NewUint32(cx, bal->attempt);
}


static JSValue
ngx_qjs_balancer_tries_get(JSContext *cx, JSValueConst this_val)
{
    ngx_js_balancer_t  *bal;

    bal = ngx_qjs_balancer_get(cx, this_val);
    if (bal == NULL) {
        return JS_EXCEPTION;
    }

    return JS_NewUint32(cx, bal->tries);
}


static JSValue
ngx_qjs_balancer_last_failure_get(JSContext *cx, JSValueConst this_val)
{
    JSValue             obj, val;
    const char         *state;
    ngx_js_balancer_t  *bal;

    bal = ngx_qjs_balancer_get(cx, this_val);
    if (bal == NULL) {
        return JS_EXCEPTION;
    }

    if (bal->last_state == 0) {
        return JS_NULL;
    }

    obj = JS_NewObject(cx);
    if (JS_IsException(obj)) {
        return JS_EXCEPTION;
    }

    state = (bal->last_state & NGX_PEER_FAILED) ? "failed" : "next";

    val = JS_NewString(cx, state);
    if (JS_IsException(val)
        || JS_DefinePropertyValueStr(cx, obj, "state", val, JS_PROP_C_W_E) < 0)
    {
        JS_FreeValue(cx, obj);
        return JS_EXCEPTION;
    }

    val = JS_NewUint32(cx, bal->last_status);
    if (JS_DefinePropertyValueStr(cx, obj, "status", val, JS_PROP_C_W_E) < 0) {
        JS_FreeValue(cx, obj);
        return JS_EXCEPTION;
    }

    val = qjs_string_create(cx, bal->last_peer.data, bal->last_peer.len);
    if (JS_IsException(val)
        || JS_DefinePropertyValueStr(cx, obj, "peer", val, JS_PROP_C_W_E) < 0)
    {
        JS_FreeValue(cx, obj);
        return JS_EXCEPTION;
    }

    return obj;
}


static JSValue
ngx_qjs_balancer_exclude(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    int                 skip;
    JSValue             peers, item, res;
    ngx_uint_t          i;
    ngx_js_balancer_t  *bal;

    bal = ngx_qjs_balancer_get(cx, this_val);
    if (bal == NULL) {
        return JS_EXCEPTION;
    }

    if (!JS_IsFunction(cx, argv[0])) {
        return JS_ThrowTypeError(cx, "\"predicate\" is not a function");
    }

    peers = ngx_qjs_balancer_peers_get(cx, this_val);
    if (JS_IsException(peers)) {
        return JS_EXCEPTION;
    }

    for (i = 0; i < bal->npeers; i++) {
        item = JS_GetPropertyUint32(cx, peers, i);
        if (JS_IsException(item)) {
            JS_FreeValue(cx, peers);
            return JS_EXCEPTION;
        }

        res = JS_Call(cx, argv[0], JS_UNDEFINED, 1, &item);
        JS_FreeValue(cx, item);

        if (JS_IsException(res)) {
            JS_FreeValue(cx, peers);
            return JS_EXCEPTION;
        }

        skip = JS_ToBool(cx, res);
        JS_FreeValue(cx, res);

        if (skip < 0) {
            JS_FreeValue(cx, peers);
            return JS_EXCEPTION;
        }

        if (skip) {
            ngx_js_balancer_exclude_peer(bal, &bal->peers[i]);
        }
    }

    JS_FreeValue(cx, peers);

    return JS_UNDEFINED;
}


static ngx_int_t
ngx_qjs_balancer_parse_opts(JSContext *cx, ngx_pool_t *pool, JSValueConst opts,
    ngx_uint_t allow_port, ngx_int_t *port, ngx_str_t *host,
    ngx_uint_t *has_host)
{
    JSValue    val;
    ngx_int_t  n;

    *port = -1;
    ngx_str_null(host);
    *has_host = 0;

    if (JS_IsUndefined(opts)) {
        return NGX_OK;
    }

    if (!JS_IsObject(opts) || JS_IsNull(opts)) {
        JS_ThrowTypeError(cx, "\"options\" must be an object");
        return NGX_ERROR;
    }

    if (allow_port) {
        val = JS_GetPropertyStr(cx, opts, "port");
        if (JS_IsException(val)) {
            return NGX_ERROR;
        }

        if (!JS_IsUndefined(val)) {
            if (ngx_qjs_integer(cx, val, &n) != NGX_OK) {
                JS_FreeValue(cx, val);
                return NGX_ERROR;
            }

            *port = n;
        }

        JS_FreeValue(cx, val);
    }

    val = JS_GetPropertyStr(cx, opts, "host");
    if (JS_IsException(val)) {
        return NGX_ERROR;
    }

    if (!JS_IsUndefined(val)) {
        if (!JS_IsString(val)) {
            JS_FreeValue(cx, val);
            JS_ThrowTypeError(cx, "\"host\" must be a string");
            return NGX_ERROR;
        }

        if (ngx_qjs_string(cx, pool, val, host) != NGX_OK) {
            JS_FreeValue(cx, val);
            return NGX_ERROR;
        }

        *has_host = 1;
    }

    JS_FreeValue(cx, val);

    return NGX_OK;
}


static JSValue
ngx_qjs_balancer_select(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    ngx_int_t                 rc, port;
    ngx_str_t                 host, err;
    ngx_uint_t                has_host;
    ngx_js_balancer_t        *bal, *peer_bal;
    ngx_qjs_balancer_peer_t  *p;

    bal = ngx_qjs_balancer_get(cx, this_val);
    if (bal == NULL) {
        return JS_EXCEPTION;
    }

    p = ngx_qjs_balancer_peer_get(cx, argv[0], &peer_bal);
    if (p == NULL) {
        return JS_EXCEPTION;
    }

    if (peer_bal != bal) {
        return JS_ThrowTypeError(cx, "peer belongs to a different balancer");
    }

    if (ngx_qjs_balancer_parse_opts(cx, bal->pool,
                                    argc > 1 ? argv[1] : JS_UNDEFINED, 1,
                                    &port, &host, &has_host)
        != NGX_OK)
    {
        return JS_EXCEPTION;
    }

    rc = ngx_js_balancer_select_peer(bal, p->peer, port, &host, has_host, &err);
    if (rc == NGX_DECLINED) {
        return JS_ThrowRangeError(cx, "%.*s", (int) err.len, err.data);
    }

    if (rc != NGX_OK) {
        return JS_ThrowOutOfMemory(cx);
    }

    return JS_UNDEFINED;
}


static JSValue
ngx_qjs_balancer_set_addr(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    ngx_int_t           rc, port;
    ngx_str_t           addr, host, err;
    ngx_uint_t          has_host;
    ngx_js_balancer_t  *bal;

    bal = ngx_qjs_balancer_get(cx, this_val);
    if (bal == NULL) {
        return JS_EXCEPTION;
    }

    if (!JS_IsString(argv[0])) {
        return JS_ThrowTypeError(cx, "\"addr\" must be a string");
    }

    if (ngx_qjs_string(cx, bal->pool, argv[0], &addr) != NGX_OK) {
        return JS_EXCEPTION;
    }

    if (ngx_qjs_balancer_parse_opts(cx, bal->pool,
                                    argc > 1 ? argv[1] : JS_UNDEFINED, 0,
                                    &port, &host, &has_host)
        != NGX_OK)
    {
        return JS_EXCEPTION;
    }

    rc = ngx_js_balancer_set_addr(bal, &addr, &host, has_host, &err);
    if (rc == NGX_DECLINED) {
        return JS_ThrowTypeError(cx, "%.*s", (int) err.len, err.data);
    }

    if (rc != NGX_OK) {
        return JS_ThrowOutOfMemory(cx);
    }

    return JS_UNDEFINED;
}


static JSValue
ngx_qjs_balancer_set_more_tries(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    ngx_int_t           rc, count;
    ngx_str_t           err;
    ngx_js_balancer_t  *bal;

    bal = ngx_qjs_balancer_get(cx, this_val);
    if (bal == NULL) {
        return JS_EXCEPTION;
    }

    if (ngx_qjs_integer(cx, argv[0], &count) != NGX_OK) {
        return JS_EXCEPTION;
    }

    rc = ngx_js_balancer_set_more_tries(bal, count, &err);
    if (rc == NGX_DECLINED) {
        return JS_ThrowRangeError(cx, "%.*s", (int) err.len, err.data);
    }

    return JS_UNDEFINED;
}


static JSValue
ngx_qjs_balancer_bind(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    ngx_int_t           rc;
    ngx_str_t           addr, err;
    ngx_js_balancer_t  *bal;

    bal = ngx_qjs_balancer_get(cx, this_val);
    if (bal == NULL) {
        return JS_EXCEPTION;
    }

    if (!JS_IsString(argv[0])) {
        return JS_ThrowTypeError(cx, "\"localAddr\" must be a string");
    }

    if (ngx_qjs_string(cx, bal->pool, argv[0], &addr) != NGX_OK) {
        return JS_EXCEPTION;
    }

    rc = ngx_js_balancer_set_bind(bal, &addr, &err);
    if (rc == NGX_DECLINED) {
        return JS_ThrowTypeError(cx, "%.*s", (int) err.len, err.data);
    }

    if (rc != NGX_OK) {
        return JS_ThrowOutOfMemory(cx);
    }

    return JS_UNDEFINED;
}


static JSValue
ngx_qjs_balancer_reject(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    ngx_int_t           rc, status;
    ngx_str_t           err;
    ngx_uint_t          has_status;
    ngx_js_balancer_t  *bal;

    bal = ngx_qjs_balancer_get(cx, this_val);
    if (bal == NULL) {
        return JS_EXCEPTION;
    }

    status = 0;
    has_status = 0;

    if (argc > 0 && !JS_IsUndefined(argv[0])) {
        if (ngx_qjs_integer(cx, argv[0], &status) != NGX_OK) {
            return JS_EXCEPTION;
        }

        has_status = 1;
    }

    rc = ngx_js_balancer_reject(bal, status, has_status, &err);
    if (rc == NGX_DECLINED) {
        return JS_ThrowRangeError(cx, "%.*s", (int) err.len, err.data);
    }

    return JS_UNDEFINED;
}


static JSValue
ngx_qjs_balancer_recreate_request(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv)
{
    ngx_int_t           rc;
    ngx_str_t           err;
    ngx_js_balancer_t  *bal;

    bal = ngx_qjs_balancer_get(cx, this_val);
    if (bal == NULL) {
        return JS_EXCEPTION;
    }

    rc = ngx_js_balancer_recreate_request(bal, &err);
    if (rc == NGX_DECLINED) {
        return JS_ThrowTypeError(cx, "%.*s", (int) err.len, err.data);
    }

    if (rc != NGX_OK) {
        return qjs_throw_error(cx, "failed to recreate request");
    }

    return JS_UNDEFINED;
}


static JSValue
ngx_qjs_balancer_peer_prop(JSContext *cx, JSValueConst this_val, int magic)
{
    ngx_js_balancer_peer_t   *peer;
    ngx_qjs_balancer_peer_t  *p;

    p = ngx_qjs_balancer_peer_get(cx, this_val, NULL);
    if (p == NULL) {
        return JS_EXCEPTION;
    }

    peer = p->peer;

    switch (magic) {
    case NGX_QJS_PEER_INDEX:
        return JS_NewUint32(cx, peer->index);

    case NGX_QJS_PEER_NAME:
        return qjs_string_create(cx, peer->name.data, peer->name.len);

    case NGX_QJS_PEER_SERVER:
        return qjs_string_create(cx, peer->server.data, peer->server.len);

    case NGX_QJS_PEER_SID:
        return qjs_string_create(cx, peer->sid.data, peer->sid.len);

    case NGX_QJS_PEER_BACKUP:
        return JS_NewBool(cx, peer->backup);

    case NGX_QJS_PEER_WEIGHT:
        return JS_NewInt64(cx, peer->weight);

    case NGX_QJS_PEER_EFFECTIVE_WEIGHT:
        return JS_NewInt64(cx, peer->effective_weight);

    case NGX_QJS_PEER_CONNS:
        return JS_NewUint32(cx, peer->conns);

    case NGX_QJS_PEER_MAX_CONNS:
        return JS_NewUint32(cx, peer->max_conns);

    case NGX_QJS_PEER_FAILS:
        return JS_NewUint32(cx, peer->fails);

    case NGX_QJS_PEER_DOWN:
        return JS_NewBool(cx, peer->down);

    case NGX_QJS_PEER_AVAILABLE:
        return JS_NewBool(cx, peer->available);

    case NGX_QJS_PEER_TRIED:
        return JS_NewBool(cx, peer->tried);

    default:
        return JS_UNDEFINED;
    }
}


static JSValue
ngx_qjs_balancer_peer_skip(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    ngx_js_balancer_t        *bal;
    ngx_qjs_balancer_peer_t  *p;

    p = ngx_qjs_balancer_peer_get(cx, this_val, &bal);
    if (p == NULL) {
        return JS_EXCEPTION;
    }

    ngx_js_balancer_exclude_peer(bal, p->peer);

    return JS_UNDEFINED;
}

#endif
