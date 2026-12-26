
/*
 * Copyright (C) hongzhidao
 * Copyright (C) F5, Inc.
 */


#include "ngx_js.h"
#include "ngx_js_http.h"


typedef struct {
    ngx_str_t        name;
    ngx_int_t        value;
} ngx_qjs_entry_t;


typedef struct {
    ngx_js_http_t    http;

    JSContext        *cx;
    ngx_qjs_event_t  *event;

    JSValue           response_value;
    JSValue           request_value;
    JSValue           headers_value;

    JSValue           promise;
    JSValue           promise_callbacks[2];
} ngx_qjs_fetch_t;


typedef struct {
    void      *data;
    JSValue    header_value;
    JSValue    body_value;
} ngx_qjs_fetch_object_t;


static ngx_int_t ngx_qjs_method_process(JSContext *cx,
    ngx_js_request_t *request);
static ngx_qjs_fetch_object_t *ngx_qjs_fetch_object_alloc(JSContext *cx,
    size_t size, int guard, JSValueConst headers);
static void *ngx_qjs_fetch_object_data(JSContext *cx, JSValueConst value,
    JSClassID class_id);
static JSValue ngx_qjs_fetch_body(JSContext *cx, JSValueConst value,
    ngx_str_t *str);
static ngx_int_t ngx_qjs_headers_inherit(JSContext *cx,
    ngx_js_headers_t *headers, ngx_js_headers_t *orig);
static ngx_int_t ngx_qjs_headers_fill(JSContext *cx, ngx_js_headers_t *headers,
    JSValue init);
static ngx_qjs_fetch_t *ngx_qjs_fetch_alloc(JSContext *cx, ngx_pool_t *pool,
    ngx_log_t *log, ngx_js_loc_conf_t *conf);
static void ngx_qjs_fetch_error(ngx_js_http_t *http, const char *err);
static void ngx_qjs_fetch_destructor(ngx_qjs_event_t *event);
static void ngx_qjs_fetch_done(ngx_qjs_fetch_t *fetch, JSValue retval,
    ngx_int_t rc);

static ngx_int_t ngx_qjs_request_ctor(JSContext *cx,
    ngx_qjs_fetch_object_t *object, ngx_url_t *u, int argc, JSValueConst *argv);

static ngx_int_t ngx_qjs_fetch_append_headers(ngx_js_http_t *http,
    ngx_js_headers_t *headers, u_char *name, size_t len, u_char *value,
    size_t vlen);
static void ngx_qjs_fetch_process_done(ngx_js_http_t *http);
static ngx_int_t ngx_qjs_headers_result(JSContext *cx,
    ngx_js_headers_rc_t rc);
static ngx_int_t ngx_qjs_headers_append(JSContext *cx,
    ngx_js_headers_t *headers, u_char *name, size_t len, u_char *value,
    size_t vlen);

static JSValue ngx_qjs_fetch_headers_ctor(JSContext *cx,
    JSValueConst new_target, int argc, JSValueConst *argv);
static ngx_js_headers_t *ngx_qjs_fetch_headers_alloc(JSContext *cx, int guard);
static JSValue ngx_qjs_fetch_headers_make(JSContext *cx, int guard);
static void ngx_qjs_fetch_headers_clear(JSRuntime *rt,
    ngx_js_headers_t *headers);
static void ngx_qjs_fetch_headers_destroy(JSRuntime *rt,
    ngx_js_headers_t *headers);
static void ngx_qjs_fetch_headers_finalizer(JSRuntime *rt, JSValue val);
static ngx_js_tb_elt_t *ngx_qjs_headers_push(JSContext *cx,
    ngx_js_headers_t *headers);
static ngx_js_headers_rc_t ngx_qjs_headers_modify(JSContext *cx,
    ngx_js_headers_t *headers, ngx_str_t name, ngx_str_t value,
    njs_bool_t replace);
static ngx_js_headers_rc_t ngx_qjs_headers_remove(JSContext *cx,
    ngx_js_headers_t *headers, u_char *name, size_t len);
static int ngx_qjs_fetch_headers_own_property(JSContext *cx,
    JSPropertyDescriptor *desc, JSValueConst obj, JSAtom prop);
static int ngx_qjs_fetch_headers_own_property_names(JSContext *cx,
    JSPropertyEnum **ptab, uint32_t *plen, JSValueConst obj);
static JSValue ngx_qjs_ext_fetch_headers_append(JSContext *cx,
    JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue ngx_qjs_ext_fetch_headers_delete(JSContext *cx,
    JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue ngx_qjs_ext_fetch_headers_foreach(JSContext *cx,
    JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue ngx_qjs_ext_fetch_headers_get(JSContext *cx,
    JSValueConst this_val, int argc, JSValueConst *argv, int magic);
static JSValue ngx_qjs_ext_fetch_headers_has(JSContext *cx,
    JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue ngx_qjs_ext_fetch_headers_set(JSContext *cx,
    JSValueConst this_val, int argc, JSValueConst *argv);

static JSValue ngx_qjs_fetch_request_ctor(JSContext *cx,
    JSValueConst new_target, int argc, JSValueConst *argv);
static JSValue ngx_qjs_fetch_request_make(JSContext *cx,
    JSValueConst new_target, int argc, JSValueConst *argv, ngx_url_t *u);
static JSValue ngx_qjs_ext_fetch_request_body(JSContext *cx,
    JSValueConst this_val, int argc, JSValueConst *argv, int magic);
static JSValue ngx_qjs_ext_fetch_request_body_used(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_ext_fetch_request_cache(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_ext_fetch_request_credentials(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_ext_fetch_request_headers(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_ext_fetch_request_field(JSContext *cx,
    JSValueConst this_val, int magic);
static JSValue ngx_qjs_ext_fetch_request_mode(JSContext *cx,
    JSValueConst this_val);
static void ngx_qjs_fetch_request_mark(JSRuntime *rt, JSValueConst val,
    JS_MarkFunc *mark_func);
static void ngx_qjs_fetch_request_finalizer(JSRuntime *rt, JSValue val);
static void ngx_qjs_fetch_request_free(JSRuntime *rt,
    ngx_qjs_fetch_object_t *object);

static JSValue ngx_qjs_fetch_response_ctor(JSContext *cx,
    JSValueConst new_target, int argc, JSValueConst *argv);
static JSValue ngx_qjs_ext_fetch_response_status(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_ext_fetch_response_status_text(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_ext_fetch_response_ok(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_ext_fetch_response_body_used(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_ext_fetch_response_headers(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_ext_fetch_response_type(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_ext_fetch_response_body(JSContext *cx,
    JSValueConst this_val, int argc, JSValueConst *argv, int magic);
static JSValue ngx_qjs_ext_fetch_response_redirected(JSContext *cx,
    JSValueConst this_val);
static JSValue ngx_qjs_ext_fetch_response_field(JSContext *cx,
    JSValueConst this_val, int magic);
static void ngx_qjs_fetch_response_mark(JSRuntime *rt, JSValueConst val,
    JS_MarkFunc *mark_func);
static void ngx_qjs_fetch_response_finalizer(JSRuntime *rt, JSValue val);
static void ngx_qjs_fetch_response_free(JSRuntime *rt,
    ngx_qjs_fetch_object_t *object);

static JSValue ngx_qjs_fetch_flag(JSContext *cx, const ngx_qjs_entry_t *entries,
    ngx_int_t value);
static ngx_int_t ngx_qjs_fetch_flag_set(JSContext *cx,
    const ngx_qjs_entry_t *entries, JSValue object, const char *prop);

static JSModuleDef *ngx_qjs_fetch_init(JSContext *cx, const char *name);


static const JSCFunctionListEntry  ngx_qjs_ext_fetch_headers_proto[] = {
    JS_CFUNC_DEF("append", 2, ngx_qjs_ext_fetch_headers_append),
    JS_CFUNC_DEF("delete", 1, ngx_qjs_ext_fetch_headers_delete),
    JS_CFUNC_DEF("forEach", 1, ngx_qjs_ext_fetch_headers_foreach),
    JS_CFUNC_MAGIC_DEF("get", 1, ngx_qjs_ext_fetch_headers_get, 0),
    JS_CFUNC_MAGIC_DEF("getAll", 1, ngx_qjs_ext_fetch_headers_get, 1),
    JS_CFUNC_DEF("has", 1, ngx_qjs_ext_fetch_headers_has),
    JS_CFUNC_DEF("set", 2, ngx_qjs_ext_fetch_headers_set),
};


static const JSCFunctionListEntry  ngx_qjs_ext_fetch_request_proto[] = {
    JS_CFUNC_MAGIC_DEF("arrayBuffer", 0, ngx_qjs_ext_fetch_request_body,
                       NGX_JS_BODY_ARRAY_BUFFER),
    JS_CGETSET_DEF("bodyUsed", ngx_qjs_ext_fetch_request_body_used, NULL),
    JS_CGETSET_DEF("cache", ngx_qjs_ext_fetch_request_cache, NULL),
    JS_CGETSET_DEF("credentials", ngx_qjs_ext_fetch_request_credentials, NULL),
    JS_CFUNC_MAGIC_DEF("json", 0, ngx_qjs_ext_fetch_request_body,
                       NGX_JS_BODY_JSON),
    JS_CGETSET_DEF("headers", ngx_qjs_ext_fetch_request_headers, NULL ),
    JS_CGETSET_MAGIC_DEF("method", ngx_qjs_ext_fetch_request_field, NULL,
                         offsetof(ngx_js_request_t, method) ),
    JS_CGETSET_DEF("mode", ngx_qjs_ext_fetch_request_mode, NULL),
    JS_CFUNC_MAGIC_DEF("text", 0, ngx_qjs_ext_fetch_request_body,
                       NGX_JS_BODY_TEXT),
    JS_CGETSET_MAGIC_DEF("url", ngx_qjs_ext_fetch_request_field, NULL,
                         offsetof(ngx_js_request_t, url) ),
};


static const JSCFunctionListEntry  ngx_qjs_ext_fetch_response_proto[] = {
    JS_CFUNC_MAGIC_DEF("arrayBuffer", 0, ngx_qjs_ext_fetch_response_body,
                       NGX_JS_BODY_ARRAY_BUFFER),
    JS_CGETSET_DEF("bodyUsed", ngx_qjs_ext_fetch_response_body_used, NULL),
    JS_CGETSET_DEF("headers", ngx_qjs_ext_fetch_response_headers, NULL ),
    JS_CFUNC_MAGIC_DEF("json", 0, ngx_qjs_ext_fetch_response_body,
                       NGX_JS_BODY_JSON),
    JS_CGETSET_DEF("ok", ngx_qjs_ext_fetch_response_ok, NULL),
    JS_CGETSET_DEF("redirected", ngx_qjs_ext_fetch_response_redirected, NULL),
    JS_CGETSET_DEF("status", ngx_qjs_ext_fetch_response_status, NULL),
    JS_CGETSET_DEF("statusText", ngx_qjs_ext_fetch_response_status_text, NULL),
    JS_CFUNC_MAGIC_DEF("text", 0, ngx_qjs_ext_fetch_response_body,
                       NGX_JS_BODY_TEXT),
    JS_CGETSET_DEF("type", ngx_qjs_ext_fetch_response_type, NULL),
    JS_CGETSET_MAGIC_DEF("url", ngx_qjs_ext_fetch_response_field, NULL,
                         offsetof(ngx_js_response_t, url) ),
};


static const JSClassDef  ngx_qjs_fetch_headers_class = {
    "Headers",
    .finalizer = ngx_qjs_fetch_headers_finalizer,
    .exotic = & (JSClassExoticMethods) {
        .get_own_property = ngx_qjs_fetch_headers_own_property,
        .get_own_property_names = ngx_qjs_fetch_headers_own_property_names,
    },
};


static const JSClassDef  ngx_qjs_fetch_request_class = {
    "Request",
    .finalizer = ngx_qjs_fetch_request_finalizer,
    .gc_mark = ngx_qjs_fetch_request_mark,
};


static const JSClassDef  ngx_qjs_fetch_response_class = {
    "Response",
    .finalizer = ngx_qjs_fetch_response_finalizer,
    .gc_mark = ngx_qjs_fetch_response_mark,
};


static const ngx_qjs_entry_t  ngx_qjs_fetch_cache_modes[] = {
    { ngx_string("default"), CACHE_MODE_DEFAULT },
    { ngx_string("no-store"), CACHE_MODE_NO_STORE },
    { ngx_string("reload"), CACHE_MODE_RELOAD },
    { ngx_string("no-cache"), CACHE_MODE_NO_CACHE },
    { ngx_string("force-cache"), CACHE_MODE_FORCE_CACHE },
    { ngx_string("only-if-cached"), CACHE_MODE_ONLY_IF_CACHED },
    { ngx_null_string, 0 },
};


static const ngx_qjs_entry_t  ngx_qjs_fetch_credentials[] = {
    { ngx_string("same-origin"), CREDENTIALS_SAME_ORIGIN },
    { ngx_string("omit"), CREDENTIALS_OMIT },
    { ngx_string("include"), CREDENTIALS_INCLUDE },
    { ngx_null_string, 0 },
};


static const ngx_qjs_entry_t  ngx_qjs_fetch_modes[] = {
    { ngx_string("no-cors"), MODE_NO_CORS },
    { ngx_string("cors"), MODE_CORS },
    { ngx_string("same-origin"), MODE_SAME_ORIGIN },
    { ngx_string("navigate"), MODE_NAVIGATE },
    { ngx_string("websocket"), MODE_WEBSOCKET },
    { ngx_null_string, 0 },
};


qjs_module_t  ngx_qjs_ngx_fetch_module = {
    .name = "fetch",
    .init = ngx_qjs_fetch_init,
};


JSValue
ngx_qjs_ext_fetch(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    void                *external;
    JSValue              init, value, promise;
    ngx_int_t            rc;
    ngx_url_t            u;
    ngx_str_t           *resolve_host;
    ngx_pool_t          *pool;
    ngx_js_ctx_t        *ctx;
    ngx_js_http_t       *http;
    ngx_qjs_fetch_t     *fetch;
    ngx_connection_t    *c;
    ngx_js_request_t    *request;
    ngx_resolver_ctx_t  *rs;

    external = JS_GetContextOpaque(cx);
    ctx = ngx_qjs_external_ctx(cx, external);
    if (ctx->engine == NULL) {
        return JS_ThrowTypeError(cx, "async operations are not allowed "
                                    "during module initialization");
    }

    c = ngx_qjs_external_connection(cx, external);
    pool = ngx_qjs_external_pool(cx, external);

    fetch = ngx_qjs_fetch_alloc(cx, pool, c->log,
                                ngx_qjs_external_loc_conf(cx, external));
    if (fetch == NULL) {
        return JS_ThrowOutOfMemory(cx);
    }

    promise = JS_DupValue(cx, fetch->promise);

    fetch->request_value = ngx_qjs_fetch_request_make(cx, JS_UNDEFINED,
                                                     argc, argv, &u);
    if (JS_IsException(fetch->request_value)) {
        goto fail;
    }

    request = ngx_qjs_fetch_object_data(cx, fetch->request_value,
                                        NGX_QJS_CLASS_ID_FETCH_REQUEST);

    if (u.host.len >= NGX_JS_HOST_MAX_LEN) {
        JS_ThrowTypeError(cx, "Host name too long");
        goto fail;
    }

    http = &fetch->http;
    http->host = u.host;
    http->port = u.port;
    http->response.url = request->url;
    http->buffer_size = ngx_qjs_external_buffer_size(cx, external);
    http->max_response_body_size =
                        ngx_qjs_external_max_response_buffer_size(cx, external);

#if (NGX_SSL)
    if (ngx_js_https(&u)) {
        http->ssl = ngx_qjs_external_ssl(cx, external);
        http->ssl_verify = ngx_qjs_external_ssl_verify(cx, external);
    }
#endif

    if (JS_IsObject(argv[1])) {
        init = argv[1];
        value = JS_GetPropertyStr(cx, init, "buffer_size");
        if (JS_IsException(value)) {
            goto fail;
        }

        if (!JS_IsUndefined(value)) {
            rc = ngx_qjs_integer(cx, value, &http->buffer_size);
            JS_FreeValue(cx, value);

            if (rc != NGX_OK) {
                goto fail;
            }
        }

        value = JS_GetPropertyStr(cx, init, "max_response_body_size");
        if (JS_IsException(value)) {
            goto fail;
        }

        if (!JS_IsUndefined(value)) {
            rc = ngx_qjs_integer(cx, value, &http->max_response_body_size);
            JS_FreeValue(cx, value);

            if (rc != NGX_OK) {
                goto fail;
            }
        }

#if (NGX_SSL)
        value = JS_GetPropertyStr(cx, init, "verify");
        if (JS_IsException(value)) {
            goto fail;
        }

        if (!JS_IsUndefined(value)) {
            http->ssl_verify = JS_ToBool(cx, value);
            JS_FreeValue(cx, value);
        }
#endif
    }

    if (http->max_response_body_size < 0) {
        JS_ThrowTypeError(cx, "max_response_body_size must be non-negative");
        goto fail;
    }

#if (NGX_SSL)
    if (http->ssl != NULL && !http->ssl_verify) {
        http->keepalive = 0;
    }
#endif

    if (request->method.len == 4
        && ngx_strncasecmp(request->method.data, (u_char *) "HEAD", 4) == 0)
    {
        http->header_only = 1;
    }

    NJS_CHB_MP_INIT(&http->chain, ctx->engine->pool);

    resolve_host = NULL;
    http->connect_port = http->port;

    if (ngx_js_conf_proxy(http->conf)) {
        if (ngx_js_conf_dynamic_proxy(http->conf)) {
            if (http->conf->eval_proxy_url(http->pool, external, http->conf,
                                           &http->proxy.url, &http->proxy.auth)
                != NGX_OK)
            {
                qjs_throw_error(cx, "failed to evaluate proxy URL");
                goto fail;
            }

        } else {
            http->proxy.url = http->conf->fetch_proxy_url;
            http->proxy.auth = http->conf->fetch_proxy_auth_header;
        }

        if (ngx_js_http_proxy(http) && http->proxy.url->addrs == NULL) {
            resolve_host = &http->proxy.url->host;
            http->connect_port = http->proxy.url->port;
        }
    }

    if (!ngx_js_http_proxy(http) && u.addrs == NULL) {
        resolve_host = &u.host;
    }

    if (ngx_js_check_no_space_or_ctrl_chars(u.host.data, u.host.len) != NGX_OK
        || ngx_js_check_no_space_or_ctrl_chars(u.uri.data, u.uri.len)
           != NGX_OK)
    {
        JS_ThrowTypeError(cx, "invalid url");
        goto fail;
    }

    ngx_js_fetch_build_request(http, request, &u.uri, &u,
                               ngx_js_http_proxy(http) && !ngx_js_https(&u));

    if (resolve_host != NULL) {
        ngx_log_debug0(NGX_LOG_DEBUG_EVENT, http->log, 0,
                       "js http fetch: resolving");

        rs = ngx_js_http_resolve(http, ngx_qjs_external_resolver(cx, external),
                               resolve_host,
                               ngx_qjs_external_resolver_timeout(cx, external));

        if (rs == NULL) {
            JS_ThrowOutOfMemory(cx);
            goto fail;
        }

        if (rs == NGX_NO_RESOLVER) {
            qjs_throw_error(cx, "no resolver defined");
            goto fail;
        }

        return promise;
    }

    http->naddrs = 1;
    http->addrs = &http->addr;

    if (ngx_js_http_proxy(http)) {
        ngx_memcpy(&http->addr, &http->proxy.url->addrs[0], sizeof(ngx_addr_t));

    } else {
        ngx_memcpy(&http->addr, &u.addrs[0], sizeof(ngx_addr_t));
    }

    ngx_js_http_connect(http);

    return promise;

fail:

    ngx_log_debug2(NGX_LOG_DEBUG_EVENT, (&fetch->http)->log, 0,
                   "js http done fetch:%p rc:%d", fetch, NGX_ERROR);

    ngx_js_del_event(ngx_qjs_external_ctx(cx, external), fetch->event);

    JS_FreeValue(cx, promise);

    return qjs_promise_result(cx, JS_EXCEPTION);
}


static JSValue
ngx_qjs_fetch_body(JSContext *cx, JSValueConst value, ngx_str_t *str)
{
    JSValue  buffer;

    ngx_str_null(str);

    if (JS_IsNullOrUndefined(value)) {
        return JS_UNDEFINED;
    }

    if (ngx_qjs_value_bytes_copy(cx, value, str) != NGX_OK) {
        return JS_EXCEPTION;
    }

    buffer = qjs_array_buffer_adopt(cx, str->data, str->len);
    if (JS_IsException(buffer)) {
        js_free(cx, str->data);
        ngx_str_null(str);
    }

    return buffer;
}


static ngx_js_headers_t *
ngx_qjs_fetch_headers_alloc(JSContext *cx, int guard)
{
    ngx_js_headers_t  *headers;

    headers = js_mallocz(cx, sizeof(ngx_js_headers_t));
    if (headers == NULL) {
        return NULL;
    }

    headers->guard = guard;
    headers->header_list.size = sizeof(ngx_js_tb_elt_t);
    headers->header_list.nalloc = 4;
    headers->header_list.last = &headers->header_list.part;
    headers->header_list.part.elts = js_malloc(cx,
                                             4 * sizeof(ngx_js_tb_elt_t));

    if (headers->header_list.part.elts == NULL) {
        js_free(cx, headers);
        return NULL;
    }

    return headers;
}


static JSValue
ngx_qjs_fetch_headers_make(JSContext *cx, int guard)
{
    JSValue            value;
    ngx_js_headers_t  *headers;

    headers = ngx_qjs_fetch_headers_alloc(cx, guard);
    if (headers == NULL) {
        return JS_EXCEPTION;
    }

    value = JS_NewObjectClass(cx, NGX_QJS_CLASS_ID_FETCH_HEADERS);
    if (JS_IsException(value)) {
        ngx_qjs_fetch_headers_destroy(JS_GetRuntime(cx), headers);
        return value;
    }

    JS_SetOpaque(value, headers);

    return value;
}


static ngx_qjs_fetch_object_t *
ngx_qjs_fetch_object_alloc(JSContext *cx, size_t size, int guard,
    JSValueConst headers)
{
    ngx_qjs_fetch_object_t  *object;

    object = js_malloc(cx, sizeof(ngx_qjs_fetch_object_t));
    if (object == NULL) {
        return NULL;
    }

    object->body_value = JS_UNDEFINED;
    object->data = js_mallocz(cx, size);
    if (object->data == NULL) {
        js_free(cx, object);
        return NULL;
    }

    object->header_value = JS_IsUndefined(headers)
                          ? ngx_qjs_fetch_headers_make(cx, guard)
                          : JS_DupValue(cx, headers);
    if (JS_IsException(object->header_value)) {
        js_free(cx, object->data);
        js_free(cx, object);
        return NULL;
    }

    return object;
}


static JSValue
ngx_qjs_fetch_headers_ctor(JSContext *cx, JSValueConst new_target, int argc,
    JSValueConst *argv)
{
    JSValue            init, proto, obj;
    ngx_int_t          rc;
    ngx_js_headers_t  *headers;

    headers = ngx_qjs_fetch_headers_alloc(cx, GUARD_NONE);
    if (headers == NULL) {
        return JS_EXCEPTION;
    }

    init = argv[0];

    if (JS_IsObject(init)) {
        rc = ngx_qjs_headers_fill(cx, headers, init);
        if (rc != NGX_OK) {
            goto failed;
        }
    }

    proto = JS_GetPropertyStr(cx, new_target, "prototype");
    if (JS_IsException(proto)) {
        goto failed;
    }

    obj = JS_NewObjectProtoClass(cx, proto, NGX_QJS_CLASS_ID_FETCH_HEADERS);
    JS_FreeValue(cx, proto);

    if (JS_IsException(obj)) {
        goto failed;
    }

    JS_SetOpaque(obj, headers);

    return obj;

failed:

    ngx_qjs_fetch_headers_destroy(JS_GetRuntime(cx), headers);

    return JS_EXCEPTION;
}


static void
ngx_qjs_fetch_headers_clear(JSRuntime *rt, ngx_js_headers_t *headers)
{
    ngx_uint_t        i;
    ngx_list_part_t  *part, *next;
    ngx_js_tb_elt_t  *h;

    part = &headers->header_list.part;

    while (part != NULL) {
        h = part->elts;
        for (i = 0; i < part->nelts; i++) {
            js_free_rt(rt, h[i].key.data);
            js_free_rt(rt, h[i].value.data);
        }

        next = part->next;
        if (part != &headers->header_list.part) {
            js_free_rt(rt, part);
        }

        part = next;
    }

    headers->header_list.part.nelts = 0;
    headers->header_list.part.next = NULL;
    headers->header_list.last = &headers->header_list.part;
}


static void
ngx_qjs_fetch_headers_destroy(JSRuntime *rt, ngx_js_headers_t *headers)
{
    ngx_qjs_fetch_headers_clear(rt, headers);
    js_free_rt(rt, headers->header_list.part.elts);
    js_free_rt(rt, headers);
}


static void
ngx_qjs_fetch_headers_finalizer(JSRuntime *rt, JSValue val)
{
    ngx_js_headers_t  *headers;

    headers = JS_GetOpaque(val, NGX_QJS_CLASS_ID_FETCH_HEADERS);
    if (headers != NULL) {
        ngx_qjs_fetch_headers_destroy(rt, headers);
    }
}


static ngx_js_tb_elt_t *
ngx_qjs_headers_push(JSContext *cx, ngx_js_headers_t *headers)
{
    ngx_uint_t        i;
    ngx_list_t       *list;
    ngx_list_part_t  *part;
    ngx_js_tb_elt_t  *h;

    list = &headers->header_list;

    for (part = &list->part; part != NULL; part = part->next) {
        h = part->elts;
        for (i = 0; i < part->nelts; i++) {
            if (h[i].hash == 0) {
                return &h[i];
            }
        }
    }

    part = list->last;
    if (part->nelts == list->nalloc) {
        part = js_malloc(cx, sizeof(ngx_list_part_t)
                             + list->nalloc * list->size);
        if (part == NULL) {
            return NULL;
        }

        part->elts = part + 1;
        part->nelts = 0;
        part->next = NULL;
        list->last->next = part;
        list->last = part;
    }

    h = part->elts;

    return &h[part->nelts++];
}


static ngx_js_headers_rc_t
ngx_qjs_headers_modify(JSContext *cx, ngx_js_headers_t *headers,
    ngx_str_t name, ngx_str_t value, njs_bool_t replace)
{
    u_char               *p;
    ngx_uint_t            i;
    ngx_list_part_t      *part;
    ngx_js_tb_elt_t      *first, *h, **ph;
    ngx_js_headers_rc_t   rc;

    p = value.data;
    ngx_js_http_trim_ows(&p, &value.len);
    if (p != value.data && value.len != 0) {
        ngx_memmove(value.data, p, value.len);
    }

    rc = NGX_JS_HEADERS_INVALID_NAME;
    if (ngx_js_check_header_name(name.data, name.len) != NGX_OK) {
        goto failed;
    }

    rc = NGX_JS_HEADERS_INVALID_VALUE;
    if (ngx_js_check_header_value(value.data, value.len) != NGX_OK) {
        goto failed;
    }

    rc = NGX_JS_HEADERS_IMMUTABLE;
    if (headers->guard == GUARD_IMMUTABLE) {
        goto failed;
    }

    first = NULL;
    for (part = &headers->header_list.part; part != NULL; part = part->next) {
        h = part->elts;
        for (i = 0; i < part->nelts; i++) {
            if (h[i].hash == 0 || h[i].key.len != name.len
                || ngx_strncasecmp(h[i].key.data, name.data, name.len) != 0)
            {
                continue;
            }

            if (first == NULL) {
                first = &h[i];
                if (replace) {
                    js_free(cx, first->value.data);
                    first->value = value;
                }

            } else if (replace) {
                js_free(cx, h[i].key.data);
                js_free(cx, h[i].value.data);
                h[i].key.data = NULL;
                h[i].value.data = NULL;
                h[i].hash = 0;
                h[i].next = NULL;
            }
        }
    }

    if (replace && first != NULL) {
        first->next = NULL;
        js_free(cx, name.data);

        return NGX_JS_HEADERS_OK;
    }

    ph = NULL;
    if (first != NULL) {
        ph = &first->next;

        while (*ph) {
            ph = &(*ph)->next;
        }
    }

    h = ngx_qjs_headers_push(cx, headers);
    if (h == NULL) {
        rc = NGX_JS_HEADERS_NOMEM;
        goto failed;
    }

    h->hash = 1;
    h->key = name;
    h->value = value;
    h->next = NULL;
    if (ph != NULL) {
        *ph = h;
    }

    return NGX_JS_HEADERS_OK;

failed:

    js_free(cx, name.data);
    js_free(cx, value.data);

    return rc;
}


static ngx_js_headers_rc_t
ngx_qjs_headers_remove(JSContext *cx, ngx_js_headers_t *headers,
    u_char *name, size_t len)
{
    ngx_uint_t        i;
    ngx_list_part_t  *part;
    ngx_js_tb_elt_t  *h;

    if (ngx_js_check_header_name(name, len) != NGX_OK) {
        return NGX_JS_HEADERS_INVALID_NAME;
    }

    if (headers->guard == GUARD_IMMUTABLE) {
        return NGX_JS_HEADERS_IMMUTABLE;
    }

    for (part = &headers->header_list.part; part != NULL; part = part->next) {
        h = part->elts;
        for (i = 0; i < part->nelts; i++) {
            if (h[i].hash != 0 && h[i].key.len == len
                && ngx_strncasecmp(h[i].key.data, name, len) == 0)
            {
                js_free(cx, h[i].key.data);
                js_free(cx, h[i].value.data);
                h[i].key.data = NULL;
                h[i].value.data = NULL;
                h[i].hash = 0;
                h[i].next = NULL;
            }
        }
    }

    return NGX_JS_HEADERS_OK;
}


static void *
ngx_qjs_fetch_object_data(JSContext *cx, JSValueConst value,
    JSClassID class_id)
{
    ngx_qjs_fetch_object_t  *object;

    object = JS_GetOpaque2(cx, value, class_id);

    return (object != NULL) ? object->data : NULL;
}


static JSValue
ngx_qjs_fetch_request_ctor(JSContext *cx, JSValueConst new_target, int argc,
    JSValueConst *argv)
{
    ngx_url_t  u;

    return ngx_qjs_fetch_request_make(cx, new_target, argc, argv, &u);
}


static JSValue
ngx_qjs_fetch_request_make(JSContext *cx, JSValueConst new_target, int argc,
    JSValueConst *argv, ngx_url_t *u)
{
    JSValue                 proto, obj;
    ngx_qjs_fetch_object_t  *object;

    object = ngx_qjs_fetch_object_alloc(cx, sizeof(ngx_js_request_t),
                                        GUARD_REQUEST, JS_UNDEFINED);
    if (object == NULL) {
        return JS_EXCEPTION;
    }

    if (ngx_qjs_request_ctor(cx, object, u, argc, argv) != NGX_OK) {
        goto failed;
    }

    if (JS_IsUndefined(new_target)) {
        obj = JS_NewObjectClass(cx, NGX_QJS_CLASS_ID_FETCH_REQUEST);

    } else {
        proto = JS_GetPropertyStr(cx, new_target, "prototype");
        if (JS_IsException(proto)) {
            goto failed;
        }

        obj = JS_NewObjectProtoClass(cx, proto, NGX_QJS_CLASS_ID_FETCH_REQUEST);
        JS_FreeValue(cx, proto);
    }

    if (JS_IsException(obj)) {
        goto failed;
    }

    JS_SetOpaque(obj, object);

    return obj;

failed:

    ngx_qjs_fetch_request_free(JS_GetRuntime(cx), object);

    return JS_EXCEPTION;
}


static ngx_int_t
ngx_qjs_request_ctor(JSContext *cx, ngx_qjs_fetch_object_t *object,
    ngx_url_t *u, int argc, JSValueConst *argv)
{
    u_char                  *p, *method;
    JSValue                  input, init, value;
    ngx_int_t                rc;
    ngx_pool_t              *pool;
    ngx_js_request_t         *orig, *request;
    ngx_qjs_fetch_object_t   *original;

    request = object->data;
    input = argv[0];
    if (JS_IsUndefined(input)) {
        JS_ThrowTypeError(cx, "1st argument is required");
        return NGX_ERROR;
    }

    /*
     * set by ngx_memzero():
     *
     *  request->url.len = 0;
     *  request->body.length = 0;
     *  request->cache_mode = CACHE_MODE_DEFAULT;
     *  request->credentials = CREDENTIALS_SAME_ORIGIN;
     *  request->mode = MODE_NO_CORS;
     */

    ngx_memzero(request, sizeof(ngx_js_request_t));

    ngx_memcpy(request->m, "GET", 3);
    request->method.data = request->m;
    request->method.len = 3;
    request->body.data = NULL;
    request->body.len = 0;
    pool = ngx_qjs_external_pool(cx, JS_GetContextOpaque(cx));

    request->headers = JS_GetOpaque(object->header_value,
                                    NGX_QJS_CLASS_ID_FETCH_HEADERS);

    if (JS_IsString(input)) {
        rc = ngx_qjs_value_bytes_copy(cx, input, &request->url);
        if (rc != NGX_OK) {
            if (!JS_HasException(cx)) {
                JS_ThrowOutOfMemory(cx);
            }

            return NGX_ERROR;
        }

    } else {
        original = JS_GetOpaque(input, NGX_QJS_CLASS_ID_FETCH_REQUEST);
        if (original == NULL) {
            JS_ThrowTypeError(cx,
                              "input is not string or a Request object");
            return NGX_ERROR;
        }

        orig = original->data;

        if (ngx_qjs_bytes_copy(cx, &request->url, &orig->url) != NGX_OK) {
            return NGX_ERROR;
        }

        request->method.len = orig->method.len;
        if (orig->method.data == orig->m) {
            ngx_memcpy(request->m, orig->m, orig->method.len);

        } else if (ngx_qjs_bytes_copy(cx, &request->method,
                                       &orig->method) != NGX_OK)
        {
            return NGX_ERROR;
        }

        request->body = orig->body;
        object->body_value = JS_DupValue(cx, original->body_value);
        request->body_used = orig->body_used;
        request->cache_mode = orig->cache_mode;
        request->credentials = orig->credentials;
        request->mode = orig->mode;

        rc = ngx_qjs_headers_inherit(cx, request->headers, orig->headers);
        if (rc != NGX_OK) {
            return NGX_ERROR;
        }
    }

    p = request->url.data;
    ngx_js_http_trim(&request->url.data, &request->url.len, 1);
    if (p != request->url.data && request->url.len != 0) {
        ngx_memmove(p, request->url.data, request->url.len);
    }

    request->url.data = p;

    ngx_memzero(u, sizeof(ngx_url_t));

    u->url = request->url;
    u->default_port = NGX_JS_HTTP_DEFAULT_PORT;
    u->uri_part = 1;
    u->no_resolve = 1;

    if (u->url.len > 7
        && ngx_strncasecmp(u->url.data, (u_char *) "http://", 7) == 0)
    {
        u->url.len -= 7;
        u->url.data += 7;

#if (NGX_SSL)
    } else if (u->url.len > 8
        && ngx_strncasecmp(u->url.data, (u_char *) "https://", 8) == 0)
    {
        u->url.len -= 8;
        u->url.data += 8;
        u->default_port = NGX_JS_HTTPS_DEFAULT_PORT;
#endif

    } else {
        JS_ThrowTypeError(cx, "unsupported URL schema (only http or https"
                              " are supported)");
        return NGX_ERROR;
    }

    if (ngx_parse_url(pool, u) != NGX_OK) {
        JS_ThrowTypeError(cx, "invalid url");
        return NGX_ERROR;
    }

    if (JS_IsObject(argv[1])) {
        init = argv[1];
        value = JS_GetPropertyStr(cx, init, "method");
        if (JS_IsException(value)) {
            return NGX_ERROR;
        }

        if (!JS_IsUndefined(value)) {
            if (request->method.data != request->m) {
                js_free(cx, request->method.data);
            }

            request->method.data = NULL;
            rc = ngx_qjs_value_bytes_copy(cx, value, &request->method);
            JS_FreeValue(cx, value);

            if (rc != NGX_OK) {
                if (!JS_HasException(cx)) {
                    JS_ThrowOutOfMemory(cx);
                }

                return NGX_ERROR;
            }
        }

        method = request->method.data;
        rc = ngx_qjs_method_process(cx, request);
        if (method != request->method.data) {
            js_free(cx, method);
        }

        if (rc != NGX_OK) {
            return NGX_ERROR;
        }

        rc = ngx_qjs_fetch_flag_set(cx, ngx_qjs_fetch_cache_modes, init,
                                    "cache");
        if (rc == NGX_ERROR) {
            return NGX_ERROR;
        }

        request->cache_mode = rc;

        rc = ngx_qjs_fetch_flag_set(cx, ngx_qjs_fetch_credentials, init,
                                    "credentials");
        if (rc == NGX_ERROR) {
            return NGX_ERROR;
        }

        request->credentials = rc;

        rc = ngx_qjs_fetch_flag_set(cx, ngx_qjs_fetch_modes, init, "mode");
        if (rc == NGX_ERROR) {
            return NGX_ERROR;
        }

        request->mode = rc;

        value = JS_GetPropertyStr(cx, init, "headers");
        if (JS_IsException(value)) {
            return NGX_ERROR;
        }

        if (!JS_IsUndefined(value)) {
            if (!JS_IsObject(value)) {
                JS_FreeValue(cx, value);
                JS_ThrowTypeError(cx, "Headers is not an object");
                return NGX_ERROR;
            }

            ngx_qjs_fetch_headers_clear(JS_GetRuntime(cx), request->headers);

            rc = ngx_qjs_headers_fill(cx, request->headers, value);
            JS_FreeValue(cx, value);

            if (rc != NGX_OK) {
                return NGX_ERROR;
            }
        }

        value = JS_GetPropertyStr(cx, init, "body");
        if (JS_IsException(value)) {
            return NGX_ERROR;
        }

        if (!JS_IsUndefined(value)) {
            JS_FreeValue(cx, object->body_value);
            object->body_value = ngx_qjs_fetch_body(cx, value, &request->body);
            if (JS_IsException(object->body_value)) {
                JS_FreeValue(cx, value);
                if (!JS_HasException(cx)) {
                    JS_ThrowOutOfMemory(cx);
                }

                return NGX_ERROR;
            }

            if (!ngx_js_headers_has(request->headers,
                                    (u_char *) "Content-Type",
                                    sizeof("Content-Type") - 1)
                && JS_IsString(value))
            {
                rc = ngx_qjs_headers_append(cx, request->headers,
                                        (u_char *) "Content-Type",
                                        sizeof("Content-Type") - 1,
                                        (u_char *) "text/plain;charset=UTF-8",
                                        sizeof("text/plain;charset=UTF-8") - 1);
                if (rc != NGX_OK) {
                    JS_FreeValue(cx, value);
                    return NGX_ERROR;
                }
            }

            JS_FreeValue(cx, value);
        }
    }

    return NGX_OK;
}


static JSValue
ngx_qjs_fetch_response_ctor(JSContext *cx, JSValueConst new_target, int argc,
    JSValueConst *argv)
{
    u_char                 *p, *end;
    JSValue                 init, value, body, proto, obj;
    njs_str_t               data;
    ngx_str_t               bd;
    ngx_int_t               rc, ret;
    const char             *str;
    ngx_js_response_t      *response;
    ngx_qjs_fetch_object_t  *object;

    object = ngx_qjs_fetch_object_alloc(cx, sizeof(ngx_js_response_t),
                                        GUARD_RESPONSE, JS_UNDEFINED);
    if (object == NULL) {
        return JS_EXCEPTION;
    }

    response = object->data;
    response->code = 200;
    response->headers = JS_GetOpaque(object->header_value,
                                     NGX_QJS_CLASS_ID_FETCH_HEADERS);
    njs_chb_init(&response->chain, JS_GetRuntime(cx),
                 qjs_chb_rt_alloc, qjs_chb_rt_free);

    init = argv[1];

    if (JS_IsObject(init)) {
        value = JS_GetPropertyStr(cx, init, "status");
        if (JS_IsException(value)) {
            goto failed;
        }

        if (!JS_IsUndefined(value)) {
            ret = ngx_qjs_integer(cx, value, &response->code);
            JS_FreeValue(cx, value);

            if (ret != NGX_OK) {
                goto failed;
            }

            if (response->code < 200 || response->code > 599) {
                JS_ThrowRangeError(cx, "status provided (%d) is "
                                      "outside of [200, 599] range",
                                   (int) response->code);
                goto failed;
            }
        }

        value = JS_GetPropertyStr(cx, init, "statusText");
        if (JS_IsException(value)) {
            goto failed;
        }

        if (!JS_IsUndefined(value)) {
            ret = ngx_qjs_value_bytes_copy(cx, value, &response->status_text);
            JS_FreeValue(cx, value);

            if (ret < 0) {
                if (!JS_HasException(cx)) {
                    JS_ThrowOutOfMemory(cx);
                }

                goto failed;
            }

            p = response->status_text.data;
            end = p + response->status_text.len;

            while (p < end) {
                if (*p != '\t' && *p < ' ') {
                    JS_ThrowTypeError(cx, "invalid Response statusText");
                    goto failed;
                }

                p++;
            }
        }

        value = JS_GetPropertyStr(cx, init, "headers");
        if (JS_IsException(value)) {
            goto failed;
        }

        if (!JS_IsUndefined(value)) {
            if (!JS_IsObject(value)) {
                JS_FreeValue(cx, value);
                JS_ThrowTypeError(cx, "Headers is not an object");
                goto failed;
            }

            rc = ngx_qjs_headers_fill(cx, response->headers, value);
            JS_FreeValue(cx, value);

            if (rc != NGX_OK) {
                goto failed;
            }
        }
    }

    body = argv[0];

    if (!JS_IsNullOrUndefined(body)) {
        str = NULL;
        if (JS_IsString(body)) {
            goto string;
        }

        if (!JS_IsException(qjs_typed_array_data(cx, body, &data))) {
            bd.data = data.start;
            bd.len = data.length;

        } else {
            JS_FreeValue(cx, JS_GetException(cx));

string:
            str = JS_ToCStringLen(cx, &bd.len, body);
            if (str == NULL) {
                goto failed;
            }

            bd.data = (u_char *) str;
        }

        njs_chb_append(&response->chain, bd.data, bd.len);

        if (str != NULL) {
            JS_FreeCString(cx, str);
        }

        if (response->chain.error != NJS_CHB_ERR_NONE) {
            JS_ThrowOutOfMemory(cx);
            goto failed;
        }

        if (JS_IsString(body)) {
            rc = ngx_qjs_headers_append(cx, response->headers,
                                      (u_char *) "Content-Type",
                                      sizeof("Content-Type") - 1,
                                      (u_char *) "text/plain;charset=UTF-8",
                                      sizeof("text/plain;charset=UTF-8") - 1);
            if (rc != NGX_OK) {
                goto failed;
            }
        }
    }

    proto = JS_GetPropertyStr(cx, new_target, "prototype");
    if (JS_IsException(proto)) {
        goto failed;
    }

    obj = JS_NewObjectProtoClass(cx, proto, NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    JS_FreeValue(cx, proto);

    if (JS_IsException(obj)) {
        goto failed;
    }

    JS_SetOpaque(obj, object);

    return obj;

failed:

    ngx_qjs_fetch_response_free(JS_GetRuntime(cx), object);

    return JS_EXCEPTION;
}


static u_char
ngx_js_upper_case(u_char c)
{
    return (u_char) ((c >= 'a' && c <= 'z') ? c & 0xDF : c);
}


static ngx_int_t
ngx_qjs_method_process(JSContext *cx, ngx_js_request_t *request)
{
    u_char           *s;
    const u_char     *p;
    const ngx_str_t  *m;

    static const ngx_str_t forbidden[] = {
        ngx_string("CONNECT"),
        ngx_string("TRACE"),
        ngx_string("TRACK"),
        ngx_null_string,
    };

    static const ngx_str_t to_normalize[] = {
        ngx_string("DELETE"),
        ngx_string("GET"),
        ngx_string("HEAD"),
        ngx_string("OPTIONS"),
        ngx_string("POST"),
        ngx_string("PUT"),
        ngx_null_string,
    };

    if (request->method.len == 0
        || ngx_js_check_no_space_or_ctrl_chars(request->method.data,
                                               request->method.len)
           != NGX_OK)
    {
        JS_ThrowTypeError(cx, "invalid Request method");
        return NGX_ERROR;
    }

    for (m = &forbidden[0]; m->len != 0; m++) {
        if (request->method.len == m->len
            && ngx_strncasecmp(request->method.data, m->data, m->len) == 0)
        {
            JS_ThrowTypeError(cx, "forbidden method: %.*s",
                              (int) m->len, m->data);
            return NGX_ERROR;
        }
    }

    for (m = &to_normalize[0]; m->len != 0; m++) {
        if (request->method.len == m->len
            && ngx_strncasecmp(request->method.data, m->data, m->len) == 0)
        {
            s = &request->m[0];
            p = m->data;

            while (*p != '\0') {
                *s++ = ngx_js_upper_case(*p++);
            }

            request->method.data = &request->m[0];
            request->method.len = m->len;
            break;
        }
    }

    return NGX_OK;
}


static ngx_int_t
ngx_qjs_headers_inherit(JSContext *cx, ngx_js_headers_t *headers,
    ngx_js_headers_t *orig)
{
    ngx_int_t         rc;
    ngx_uint_t        i;
    ngx_list_part_t  *part;
    ngx_js_tb_elt_t  *h;

    part = &orig->header_list.part;
    h = part->elts;

    for (i = 0; /* void */; i++) {

        if (i >= part->nelts) {
            if (part->next == NULL) {
                break;
            }

            part = part->next;
            h = part->elts;
            i = 0;
        }

        if (h[i].hash == 0) {
            continue;
        }

        rc = ngx_qjs_headers_append(cx, headers, h[i].key.data, h[i].key.len,
                                    h[i].value.data, h[i].value.len);
        if (rc != NGX_OK) {
            return NGX_ERROR;
        }
    }

    return NGX_OK;
}


static ngx_int_t
ngx_qjs_headers_fill_header_free(JSContext *cx, ngx_js_headers_t *headers,
    JSValue prop_name, JSValue prop_value)
{
    ngx_str_t            name, value;
    ngx_js_headers_rc_t  rc;

    if (ngx_qjs_value_bytes_copy(cx, prop_name, &name) != NGX_OK) {
        if (!JS_HasException(cx)) {
            JS_ThrowOutOfMemory(cx);
        }

        JS_FreeValue(cx, prop_name);
        JS_FreeValue(cx, prop_value);
        return NGX_ERROR;
    }

    if (ngx_qjs_value_bytes_copy(cx, prop_value, &value) != NGX_OK) {
        if (!JS_HasException(cx)) {
            JS_ThrowOutOfMemory(cx);
        }

        JS_FreeValue(cx, prop_name);
        JS_FreeValue(cx, prop_value);
        js_free(cx, name.data);

        return NGX_ERROR;
    }

    rc = ngx_qjs_headers_modify(cx, headers, name, value, 0);

    JS_FreeValue(cx, prop_name);
    JS_FreeValue(cx, prop_value);

    return ngx_qjs_headers_result(cx, rc);
}


static ngx_int_t
ngx_qjs_headers_fill(JSContext *cx, ngx_js_headers_t *headers, JSValue init)
{
    JSValue            header, prop_name, prop_value;
    uint32_t           i, len, length;
    ngx_int_t          rc;
    JSPropertyEnum    *tab;
    ngx_js_headers_t  *hh;

    hh = JS_GetOpaque(init, NGX_QJS_CLASS_ID_FETCH_HEADERS);
    if (hh != NULL) {
        return ngx_qjs_headers_inherit(cx, headers, hh);
    }

    if (JS_GetOwnPropertyNames(cx, &tab, &len, init,
                               JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
        return NGX_ERROR;
    }

    if (qjs_is_array(cx, init)) {
        for (i = 0; i < len; i++) {
            header = JS_GetPropertyUint32(cx, init, i);
            if (JS_IsException(header)) {
                goto fail;
            }

            if (qjs_array_length(cx, header, &length)) {
                JS_FreeValue(cx, header);
                goto fail;
            }

            if (length != 2) {
                JS_FreeValue(cx, header);
                JS_ThrowTypeError(cx,
                                  "header does not contain exactly two items");
                goto fail;
            }

            prop_name = JS_GetPropertyUint32(cx, header, 0);
            prop_value = JS_GetPropertyUint32(cx, header, 1);

            JS_FreeValue(cx, header);

            rc = ngx_qjs_headers_fill_header_free(cx, headers, prop_name,
                                                   prop_value);
            if (rc != NGX_OK) {
                goto fail;
            }
        }

    } else {

        for (i = 0; i < len; i++) {
            prop_name = JS_AtomToString(cx, tab[i].atom);

            prop_value = JS_GetProperty(cx, init, tab[i].atom);
            if (JS_IsException(prop_value)) {
                JS_FreeValue(cx, prop_name);
                goto fail;
            }

            rc = ngx_qjs_headers_fill_header_free(cx, headers, prop_name,
                                                   prop_value);
            if (rc != NGX_OK) {
                goto fail;
            }
        }
    }

    qjs_free_prop_enum(cx, tab, len);

    return NGX_OK;

fail:

    qjs_free_prop_enum(cx, tab, len);

    return NGX_ERROR;
}


static ngx_qjs_fetch_t *
ngx_qjs_fetch_alloc(JSContext *cx, ngx_pool_t *pool, ngx_log_t *log,
    ngx_js_loc_conf_t *conf)
{
    ngx_js_ctx_t     *ctx;
    ngx_js_http_t    *http;
    ngx_qjs_fetch_t  *fetch;
    ngx_qjs_event_t  *event;

    fetch = ngx_pcalloc(pool, sizeof(ngx_qjs_fetch_t));
    if (fetch == NULL) {
        return NULL;
    }

    /*
     * set by ngx_pcalloc():
     *
     * fetch->http.proxy.state = HTTP_STATE_DIRECT;
     */

    http = &fetch->http;

    fetch->response_value = JS_UNDEFINED;
    fetch->request_value = JS_UNDEFINED;
    fetch->headers_value = ngx_qjs_fetch_headers_make(cx, GUARD_RESPONSE);
    if (JS_IsException(fetch->headers_value)) {
        return NULL;
    }

    http->response.headers = JS_GetOpaque(fetch->headers_value,
                                          NGX_QJS_CLASS_ID_FETCH_HEADERS);
    njs_chb_init(&http->response.chain, JS_GetRuntime(cx),
                 qjs_chb_rt_alloc, qjs_chb_rt_free);

    http->pool = pool;
    http->log = log;

    http->conf = conf;

    http->content_length_n = -1;
    http->keepalive = (conf->fetch_keepalive > 0
                       && !ngx_js_conf_dynamic_proxy(conf));

    http->append_headers = ngx_qjs_fetch_append_headers;
    http->ready_handler = ngx_qjs_fetch_process_done;
    http->error_handler = ngx_qjs_fetch_error;

    fetch->promise = JS_NewPromiseCapability(cx, fetch->promise_callbacks);
    if (JS_IsException(fetch->promise)) {
        JS_FreeValue(cx, fetch->headers_value);
        return NULL;
    }

    event = ngx_palloc(pool, sizeof(ngx_qjs_event_t));
    if (event == NULL) {
        goto fail;
    }

    ctx = ngx_qjs_external_ctx(cx, JS_GetContextOpaque(cx));

    event->ctx = cx;
    event->destructor = ngx_qjs_fetch_destructor;
    event->fd = ctx->event_id++;
    event->data = fetch;

    ngx_js_add_event(ctx, event);

    fetch->cx = cx;
    fetch->event = event;

    ngx_log_debug1(NGX_LOG_DEBUG_EVENT, log, 0, "js http alloc:%p", fetch);

    return fetch;

fail:

    JS_FreeValue(cx, fetch->headers_value);
    JS_FreeValue(cx, fetch->promise);
    JS_FreeValue(cx, fetch->promise_callbacks[0]);
    JS_FreeValue(cx, fetch->promise_callbacks[1]);

    qjs_throw_error(cx, "internal error");

    return NULL;
}


static void
ngx_qjs_fetch_error(ngx_js_http_t *http, const char *err)
{
    JSValue           reason;
    ngx_qjs_fetch_t  *fetch;

    fetch = (ngx_qjs_fetch_t *) http;

    JS_FreeValue(fetch->cx, fetch->response_value);
    fetch->response_value = qjs_new_error(fetch->cx);
    if (JS_IsException(fetch->response_value)) {
        fetch->response_value = JS_UNDEFINED;
        goto done;
    }

    reason = JS_NewString(fetch->cx, err);
    if (JS_IsException(reason)) {
        goto done;
    }

    if (JS_SetPropertyStr(fetch->cx, fetch->response_value, "message",
                          reason) < 0)
    {
        goto done;
    }

done:

    ngx_qjs_fetch_done(fetch, fetch->response_value, NGX_ERROR);
}


static void
ngx_qjs_fetch_destructor(ngx_qjs_event_t *event)
{
    JSContext        *cx;
    ngx_js_http_t    *http;
    ngx_qjs_fetch_t  *fetch;

    cx = event->ctx;
    fetch = event->data;
    http = &fetch->http;

    ngx_log_debug1(NGX_LOG_DEBUG_EVENT, http->log, 0, "js http destructor:%p",
                   fetch);

    ngx_js_http_resolve_done(http);
    ngx_js_http_close_peer(http);

    njs_chb_destroy(&http->response.chain);

    JS_FreeValue(cx, fetch->promise_callbacks[0]);
    JS_FreeValue(cx, fetch->promise_callbacks[1]);
    JS_FreeValue(cx, fetch->promise);
    JS_FreeValue(cx, fetch->response_value);
    JS_FreeValue(cx, fetch->request_value);
    JS_FreeValue(cx, fetch->headers_value);
}


static void
ngx_qjs_fetch_done(ngx_qjs_fetch_t *fetch, JSValue retval, ngx_int_t rc)
{
    void             *external;
    JSValue           action;
    JSContext        *cx;
    ngx_js_ctx_t     *ctx;
    ngx_js_http_t    *http;
    ngx_qjs_event_t  *event;

    http = &fetch->http;

    ngx_log_debug2(NGX_LOG_DEBUG_EVENT, http->log, 0,
                   "js http done fetch:%p rc:%i", fetch, rc);

    ngx_js_http_close_peer(http);

    if (fetch->event != NULL) {
        action = fetch->promise_callbacks[(rc != NGX_OK)];

        cx = fetch->cx;
        event = fetch->event;

        rc = ngx_qjs_call(cx, action, &retval, 1);

        external = JS_GetContextOpaque(cx);
        ctx = ngx_qjs_external_ctx(cx, external);
        ngx_js_del_event(ctx, event);

        ngx_qjs_external_event_finalize(cx)(external, rc);
    }
}


static ngx_int_t
ngx_qjs_fetch_append_headers(ngx_js_http_t *http, ngx_js_headers_t *headers,
    u_char *name, size_t len, u_char *value, size_t vlen)
{
    ngx_qjs_fetch_t  *fetch;

    fetch = (ngx_qjs_fetch_t *) http;

    return ngx_qjs_headers_append(fetch->cx, http->response.headers,
                                  name, len, value, vlen);
}


static void
ngx_qjs_fetch_process_done(ngx_js_http_t *http)
{
    JSValue                 value;
    ngx_qjs_fetch_t         *fetch;
    ngx_js_response_t      *response;
    ngx_qjs_fetch_object_t  *object;

    fetch = (ngx_qjs_fetch_t *) http;

    object = ngx_qjs_fetch_object_alloc(fetch->cx, sizeof(ngx_js_response_t),
                                        GUARD_IMMUTABLE, fetch->headers_value);
    if (object == NULL) {
        ngx_qjs_fetch_error(http, "fetch response creation failed");
        return;
    }

    response = object->data;
    response->headers = JS_GetOpaque(object->header_value,
                                     NGX_QJS_CLASS_ID_FETCH_HEADERS);
    response->code = http->response.code;

    if (ngx_qjs_bytes_copy(fetch->cx, &response->url,
                           &http->response.url) != NGX_OK
        || ngx_qjs_bytes_copy(fetch->cx, &response->status_text,
                              &http->response.status_text) != NGX_OK)
    {
        ngx_qjs_fetch_response_free(JS_GetRuntime(fetch->cx), object);
        ngx_qjs_fetch_error(http, "fetch response creation failed");
        return;
    }

    value = JS_NewObjectClass(fetch->cx, NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (JS_IsException(value)) {
        ngx_qjs_fetch_response_free(JS_GetRuntime(fetch->cx), object);
        ngx_qjs_fetch_error(http, "fetch response creation failed");
        return;
    }

    response->chain = http->response.chain;
    njs_chb_init(&http->response.chain, JS_GetRuntime(fetch->cx),
                 qjs_chb_rt_alloc, qjs_chb_rt_free);

    JS_SetOpaque(value, object);
    fetch->response_value = value;

    ngx_qjs_fetch_done(fetch, fetch->response_value, NGX_OK);
}


static ngx_int_t
ngx_qjs_headers_result(JSContext *cx, ngx_js_headers_rc_t rc)
{
    if (rc == NGX_JS_HEADERS_OK) {
        return NGX_OK;
    }

    if (rc == NGX_JS_HEADERS_NOMEM) {
        JS_ThrowOutOfMemory(cx);

    } else {
        JS_ThrowTypeError(cx, "%s", ngx_js_headers_error(rc));
    }

    return NGX_ERROR;
}


static ngx_int_t
ngx_qjs_headers_append(JSContext *cx, ngx_js_headers_t *headers,
    u_char *name, size_t len, u_char *value, size_t vlen)
{
    ngx_str_t            source, key, data;
    ngx_js_headers_rc_t  rc;

    source.data = name;
    source.len = len;
    if (ngx_qjs_bytes_copy(cx, &key, &source) != NGX_OK) {
        return NGX_ERROR;
    }

    source.data = value;
    source.len = vlen;
    if (ngx_qjs_bytes_copy(cx, &data, &source) != NGX_OK) {
        js_free(cx, key.data);
        return NGX_ERROR;
    }

    rc = ngx_qjs_headers_modify(cx, headers, key, data, 0);

    return ngx_qjs_headers_result(cx, rc);
}


static int
ngx_qjs_headers_key_cmp(const void *a, const void *b)
{
    int               rc;
    const ngx_str_t  *s1, *s2;

    s1 = a;
    s2 = b;

    rc = ngx_memcmp(s1->data, s2->data, ngx_min(s1->len, s2->len));
    if (rc != 0) {
        return rc;
    }

    return (s1->len > s2->len) - (s1->len < s2->len);
}


static ngx_int_t
ngx_qjs_headers_unique_keys(JSContext *cx, ngx_js_headers_t *headers,
    ngx_str_t **pkeys, uint32_t *plen)
{
    int               ret;
    u_char           *low;
    size_t            cap, k;
    JSAtom            low_key;
    JSValue           seen;
    uint32_t          n;
    ngx_str_t        *keys;
    ngx_uint_t        i;
    ngx_list_part_t  *part;
    ngx_js_tb_elt_t  *h;

    cap = 0;

    for (part = &headers->header_list.part; part != NULL; part = part->next) {
        cap += part->nelts;
    }

    if (cap == 0) {
        *pkeys = NULL;
        *plen = 0;
        return NGX_OK;
    }

    keys = js_malloc(cx, sizeof(ngx_str_t) * cap);
    if (keys == NULL) {
        return NGX_ERROR;
    }

    seen = JS_NewObjectProto(cx, JS_NULL);
    if (JS_IsException(seen)) {
        js_free(cx, keys);
        return NGX_ERROR;
    }

    n = 0;
    part = &headers->header_list.part;
    h = part->elts;

    for (i = 0; /* void */; i++) {

        if (i >= part->nelts) {
            if (part->next == NULL) {
                break;
            }

            part = part->next;
            h = part->elts;
            i = 0;
        }

        if (h[i].hash == 0) {
            continue;
        }

        for (k = 0; k < h[i].key.len; k++) {
            if (h[i].key.data[k] >= 'A' && h[i].key.data[k] <= 'Z') {
                break;
            }
        }

        if (k == h[i].key.len) {
            low_key = JS_NewAtomLen(cx, (const char *) h[i].key.data,
                                    h[i].key.len);

        } else {
            low = js_malloc(cx, h[i].key.len);
            if (low == NULL) {
                goto fail;
            }

            ngx_strlow(low, h[i].key.data, h[i].key.len);
            low_key = JS_NewAtomLen(cx, (const char *) low, h[i].key.len);
            js_free(cx, low);
        }

        if (low_key == JS_ATOM_NULL) {
            goto fail;
        }

        ret = JS_GetOwnProperty(cx, NULL, seen, low_key);
        if (ret != 0) {
            JS_FreeAtom(cx, low_key);
            if (ret < 0) {
                goto fail;
            }

            continue;
        }

        if (JS_DefinePropertyValue(cx, seen, low_key, JS_UNDEFINED, 0) < 0) {
            JS_FreeAtom(cx, low_key);
            goto fail;
        }

        JS_FreeAtom(cx, low_key);

        keys[n++] = h[i].key;
    }

    JS_FreeValue(cx, seen);

    if (n == 0) {
        js_free(cx, keys);
        keys = NULL;

    } else if (n > 1) {
        ngx_qsort(keys, n, sizeof(ngx_str_t), ngx_qjs_headers_key_cmp);
    }

    *pkeys = keys;
    *plen = n;

    return NGX_OK;

fail:

    JS_FreeValue(cx, seen);
    js_free(cx, keys);

    return NGX_ERROR;
}


static JSValue
ngx_qjs_headers_ext_keys(JSContext *cx, JSValue value)
{
    JSValue            keys, item;
    uint32_t           i, n;
    ngx_str_t         *list;
    ngx_js_headers_t  *headers;

    headers = JS_GetOpaque2(cx, value, NGX_QJS_CLASS_ID_FETCH_HEADERS);
    if (headers == NULL) {
        return JS_NULL;
    }

    if (ngx_qjs_headers_unique_keys(cx, headers, &list, &n) != NGX_OK) {
        return JS_EXCEPTION;
    }

    keys = JS_NewArray(cx);
    if (JS_IsException(keys)) {
        js_free(cx, list);
        return JS_EXCEPTION;
    }

    for (i = 0; i < n; i++) {
        item = JS_NewStringLen(cx, (const char *) list[i].data, list[i].len);
        if (JS_IsException(item)) {
            goto fail;
        }

        if (JS_DefinePropertyValueUint32(cx, keys, i, item, JS_PROP_C_W_E) < 0)
        {
            goto fail;
        }
    }

    js_free(cx, list);

    return keys;

fail:

    js_free(cx, list);
    JS_FreeValue(cx, keys);

    return JS_EXCEPTION;
}


static JSValue
ngx_qjs_headers_get(JSContext *cx, JSValue this_val, ngx_str_t *name,
    int as_array)
{
    int                ret;
    JSValue            retval, value;
    njs_chb_t          chain;
    ngx_uint_t         i;
    ngx_list_part_t   *part;
    ngx_js_tb_elt_t   *h, *ph;
    ngx_js_headers_t  *headers;

    headers = JS_GetOpaque2(cx, this_val, NGX_QJS_CLASS_ID_FETCH_HEADERS);
    if (headers == NULL) {
        return JS_NULL;
    }

    part = &headers->header_list.part;
    h = part->elts;
    ph = NULL;

    for (i = 0; /* void */; i++) {

        if (i >= part->nelts) {
            if (part->next == NULL) {
                break;
            }

            part = part->next;
            h = part->elts;
            i = 0;
        }

        if (h[i].hash == 0) {
            continue;
        }

        if (h[i].key.len == name->len
            && ngx_strncasecmp(h[i].key.data, name->data, name->len) == 0)
        {
            ph = &h[i];
            break;
        }
    }

    if (as_array) {
        retval = JS_NewArray(cx);
        if (JS_IsException(retval)) {
            return JS_EXCEPTION;
        }

        i = 0;
        while (ph != NULL) {
            value = JS_NewStringLen(cx, (const char *) ph->value.data,
                                    ph->value.len);
            if (JS_IsException(value)) {
                JS_FreeValue(cx, retval);
                return JS_EXCEPTION;
            }

            ret = JS_DefinePropertyValueUint32(cx, retval, i, value,
                                               JS_PROP_C_W_E);
            if (ret < 0) {
                JS_FreeValue(cx, retval);
                return JS_EXCEPTION;
            }

            i++;
            ph = ph->next;
        }

        return retval;
    }

    if (ph == NULL) {
        return JS_NULL;
    }

    NJS_CHB_CTX_INIT(&chain, cx);

    h = ph;

    for ( ;; ) {
        njs_chb_append(&chain, h->value.data, h->value.len);

        if (h->next == NULL) {
            break;
        }

        njs_chb_append_literal(&chain, ", ");
        h = h->next;
    }

    retval = qjs_string_create_chb(cx, &chain);

    return retval;
}


static int
ngx_qjs_fetch_headers_own_property(JSContext *cx, JSPropertyDescriptor *desc,
    JSValueConst obj, JSAtom prop)
{
    JSValue    value;
    ngx_str_t  name;

    name.data = (u_char *) JS_AtomToCString(cx, prop);
    if (name.data == NULL) {
        return -1;
    }

    name.len = ngx_strlen(name.data);

    value = ngx_qjs_headers_get(cx, obj, &name, 0);
    JS_FreeCString(cx, (char *) name.data);

    if (JS_IsException(value)) {
        return -1;
    }

    if (JS_IsNull(value)) {
        return 0;
    }

    if (desc == NULL) {
        JS_FreeValue(cx, value);

    } else {
        desc->flags = JS_PROP_ENUMERABLE;
        desc->getter = JS_UNDEFINED;
        desc->setter = JS_UNDEFINED;
        desc->value = value;
    }

    return 1;
}


static int
ngx_qjs_fetch_headers_own_property_names(JSContext *cx, JSPropertyEnum **ptab,
    uint32_t *plen, JSValueConst obj)
{
    uint32_t           i, n;
    ngx_str_t         *list;
    JSPropertyEnum    *tab;
    ngx_js_headers_t  *headers;

    headers = JS_GetOpaque(obj, NGX_QJS_CLASS_ID_FETCH_HEADERS);
    if (headers == NULL) {
        (void) JS_ThrowTypeError(cx, "\"this\" is not a Headers object");
        return -1;
    }

    if (ngx_qjs_headers_unique_keys(cx, headers, &list, &n) != NGX_OK) {
        return -1;
    }

    if (n == 0) {
        *ptab = NULL;
        *plen = 0;
        return 0;
    }

    tab = js_malloc(cx, sizeof(JSPropertyEnum) * n);
    if (tab == NULL) {
        js_free(cx, list);
        return -1;
    }

    for (i = 0; i < n; i++) {
        tab[i].atom = JS_NewAtomLen(cx, (const char *) list[i].data,
                                    list[i].len);
        if (tab[i].atom == JS_ATOM_NULL) {
            qjs_free_prop_enum(cx, tab, i);
            js_free(cx, list);
            return -1;
        }

        tab[i].is_enumerable = 1;
    }

    js_free(cx, list);

    *ptab = tab;
    *plen = n;

    return 0;
}


static JSValue
ngx_qjs_ext_fetch_headers_append(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv)
{
    ngx_int_t          rc;
    ngx_js_headers_t  *headers;

    headers = JS_GetOpaque(this_val, NGX_QJS_CLASS_ID_FETCH_HEADERS);
    if (headers == NULL) {
        return JS_ThrowTypeError(cx,
                                 "\"this\" is not fetch headers object");
    }

    rc = ngx_qjs_headers_fill_header_free(cx, headers,
                                          JS_DupValue(cx, argv[0]),
                                          JS_DupValue(cx, argv[1]));
    if (rc != NGX_OK) {
        return JS_EXCEPTION;
    }

    return JS_UNDEFINED;
}


static JSValue
ngx_qjs_ext_fetch_headers_delete(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv)
{
    ngx_str_t            name;
    ngx_js_headers_t    *headers;
    ngx_js_headers_rc_t  rc;

    headers = JS_GetOpaque(this_val, NGX_QJS_CLASS_ID_FETCH_HEADERS);
    if (headers == NULL) {
        return JS_ThrowTypeError(cx,
                                 "\"this\" is not fetch headers object");
    }

    name.data = (u_char *) JS_ToCStringLen(cx, &name.len, argv[0]);
    if (name.data == NULL) {
        return JS_EXCEPTION;
    }

    rc = ngx_qjs_headers_remove(cx, headers, name.data, name.len);
    JS_FreeCString(cx, (const char *) name.data);
    if (ngx_qjs_headers_result(cx, rc) != NGX_OK) {
        return JS_EXCEPTION;
    }

    return JS_UNDEFINED;
}


static JSValue
ngx_qjs_ext_fetch_headers_foreach(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv)
{
    JSValue            callback, keys, key;
    JSValue            header, retval, arguments[2];
    uint32_t           length;;
    ngx_str_t          name;
    ngx_uint_t         i;
    ngx_js_headers_t  *headers;

    headers = JS_GetOpaque(this_val, NGX_QJS_CLASS_ID_FETCH_HEADERS);
    if (headers == NULL) {
        return JS_ThrowTypeError(cx,
                                 "\"this\" is not fetch headers object");
    }

    callback = argv[0];

    if (!JS_IsFunction(cx, callback)) {
        return JS_ThrowTypeError(cx, "\"callback\" is not a function");
    }

    keys = ngx_qjs_headers_ext_keys(cx, this_val);
    if (JS_IsException(keys)) {
        return JS_EXCEPTION;
    }

    if (qjs_array_length(cx, keys, &length)) {
        goto fail;
    }

    for (i = 0; i < length; i++) {
        key = JS_GetPropertyUint32(cx, keys, i);
        if (JS_IsException(key)) {
            goto fail;
        }

        name.data = (u_char *) JS_ToCStringLen(cx, &name.len, key);
        if (name.data == NULL) {
            JS_FreeValue(cx, key);
            goto fail;
        }

        header = ngx_qjs_headers_get(cx, this_val, &name, 0);
        JS_FreeCString(cx, (char *) name.data);
        if (JS_IsException(header)) {
            JS_FreeValue(cx, key);
            goto fail;
        }

        arguments[0] = key;
        arguments[1] = header;

        retval = JS_Call(cx, callback, JS_UNDEFINED, 2, arguments);

        JS_FreeValue(cx, key);
        JS_FreeValue(cx, header);
        if (JS_IsException(retval)) {
            goto fail;
        }

        JS_FreeValue(cx, retval);
    }

    JS_FreeValue(cx, keys);

    return JS_UNDEFINED;

fail:

    JS_FreeValue(cx, keys);

    return JS_EXCEPTION;
}


static JSValue
ngx_qjs_ext_fetch_headers_get(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv, int magic)
{
    JSValue    ret;
    ngx_str_t  name;

    name.data = (u_char *) JS_ToCStringLen(cx, &name.len, argv[0]);
    if (name.data == NULL) {
        return JS_EXCEPTION;
    }

    ret = ngx_qjs_headers_get(cx, this_val, &name, magic);

    JS_FreeCString(cx, (char *) name.data);

    return ret;
}


static JSValue
ngx_qjs_ext_fetch_headers_has(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv)
{
    JSValue    retval;
    ngx_int_t  rc;
    ngx_str_t  name;

    name.data = (u_char *) JS_ToCStringLen(cx, &name.len, argv[0]);
    if (name.data == NULL) {
        return JS_EXCEPTION;
    }

    retval = ngx_qjs_headers_get(cx, this_val, &name, 0);
    JS_FreeCString(cx, (char *) name.data);
    if (JS_IsException(retval)) {
        return JS_EXCEPTION;
    }

    rc = !JS_IsNull(retval);
    JS_FreeValue(cx, retval);

    return JS_NewBool(cx, rc);
}


static JSValue
ngx_qjs_ext_fetch_headers_set(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv)
{
    ngx_int_t            ret;
    ngx_str_t            name, value, key;
    ngx_js_headers_t    *headers;
    ngx_js_headers_rc_t  rc;

    headers = JS_GetOpaque(this_val, NGX_QJS_CLASS_ID_FETCH_HEADERS);
    if (headers == NULL) {
        return JS_ThrowTypeError(cx,
                                 "\"this\" is not fetch headers object");
    }

    name.data = (u_char *) JS_ToCStringLen(cx, &name.len, argv[0]);
    if (name.data == NULL) {
        return JS_EXCEPTION;
    }

    ret = ngx_qjs_bytes_copy(cx, &key, &name);
    JS_FreeCString(cx, (const char *) name.data);
    if (ret != NGX_OK) {
        return JS_EXCEPTION;
    }

    ret = ngx_qjs_value_bytes_copy(cx, argv[1], &value);
    if (ret != NGX_OK) {
        js_free(cx, key.data);

        if (!JS_HasException(cx)) {
            JS_ThrowOutOfMemory(cx);
        }

        return JS_EXCEPTION;
    }

    rc = ngx_qjs_headers_modify(cx, headers, key, value, 1);
    if (ngx_qjs_headers_result(cx, rc) != NGX_OK) {
        return JS_EXCEPTION;
    }

    return JS_UNDEFINED;
}


static JSValue
ngx_qjs_ext_fetch_request_body(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv, int magic)
{
    char *             string;
    JSValue            result;
    ngx_js_request_t  *request;

    request = ngx_qjs_fetch_object_data(cx, this_val,
                                        NGX_QJS_CLASS_ID_FETCH_REQUEST);
    if (request == NULL) {
        return JS_UNDEFINED;
    }

    if (request->body_used) {
        return JS_ThrowTypeError(cx, "body stream already read");
    }

    request->body_used = 1;

    switch (magic) {
    case NGX_JS_BODY_ARRAY_BUFFER:
        result = JS_NewArrayBufferCopy(cx, request->body.data,
                                       request->body.len);
        if (JS_IsException(result)) {
            return JS_ThrowOutOfMemory(cx);
        }

        break;

    case NGX_JS_BODY_JSON:
    case NGX_JS_BODY_TEXT:
    default:
        result = qjs_string_create(cx, request->body.data, request->body.len);
        if (JS_IsException(result)) {
            return JS_ThrowOutOfMemory(cx);
        }

        if (magic == NGX_JS_BODY_JSON) {
            string = js_malloc(cx, request->body.len + 1);

            JS_FreeValue(cx, result);
            result = JS_UNDEFINED;

            if (string == NULL) {
                return JS_ThrowOutOfMemory(cx);
            }

            ngx_memcpy(string, request->body.data, request->body.len);
            string[request->body.len] = '\0';

            /* 'string' must be zero terminated. */
            result = JS_ParseJSON(cx, string, request->body.len, "<input>");
            js_free(cx, string);
            if (JS_IsException(result)) {
                break;
            }
        }
    }

    return qjs_promise_result(cx, result);
}


static JSValue
ngx_qjs_ext_fetch_request_body_used(JSContext *cx, JSValueConst this_val)
{
    ngx_js_request_t  *request;

    request = ngx_qjs_fetch_object_data(cx, this_val,
                                        NGX_QJS_CLASS_ID_FETCH_REQUEST);
    if (request == NULL) {
        return JS_UNDEFINED;
    }

    return JS_NewBool(cx, request->body_used);
}


static JSValue
ngx_qjs_ext_fetch_request_cache(JSContext *cx, JSValueConst this_val)
{
    ngx_js_request_t  *request;

    request = ngx_qjs_fetch_object_data(cx, this_val,
                                        NGX_QJS_CLASS_ID_FETCH_REQUEST);
    if (request == NULL) {
        return JS_UNDEFINED;
    }

    return ngx_qjs_fetch_flag(cx, ngx_qjs_fetch_cache_modes,
                              request->cache_mode);
}


static JSValue
ngx_qjs_ext_fetch_request_credentials(JSContext *cx, JSValueConst this_val)
{
    ngx_js_request_t  *request;

    request = ngx_qjs_fetch_object_data(cx, this_val,
                                        NGX_QJS_CLASS_ID_FETCH_REQUEST);
    if (request == NULL) {
        return JS_UNDEFINED;
    }

    return ngx_qjs_fetch_flag(cx, ngx_qjs_fetch_credentials,
                              request->credentials);
}


static JSValue
ngx_qjs_ext_fetch_request_headers(JSContext *cx, JSValueConst this_val)
{
    ngx_qjs_fetch_object_t  *object;

    object = JS_GetOpaque2(cx, this_val, NGX_QJS_CLASS_ID_FETCH_REQUEST);
    if (object == NULL) {
        return JS_UNDEFINED;
    }

    return JS_DupValue(cx, object->header_value);
}


static JSValue
ngx_qjs_ext_fetch_request_field(JSContext *cx, JSValueConst this_val, int magic)
{
    ngx_str_t         *field;
    ngx_js_request_t  *request;

    request = ngx_qjs_fetch_object_data(cx, this_val,
                                        NGX_QJS_CLASS_ID_FETCH_REQUEST);
    if (request == NULL) {
        return JS_UNDEFINED;
    }

    field = (ngx_str_t *) ((u_char *) request + magic);

    return qjs_string_create(cx, field->data, field->len);
}


static JSValue
ngx_qjs_ext_fetch_request_mode(JSContext *cx, JSValueConst this_val)
{
    ngx_js_request_t  *request;

    request = ngx_qjs_fetch_object_data(cx, this_val,
                                        NGX_QJS_CLASS_ID_FETCH_REQUEST);
    if (request == NULL) {
        return JS_UNDEFINED;
    }

    return ngx_qjs_fetch_flag(cx, ngx_qjs_fetch_modes, request->mode);
}


static void
ngx_qjs_fetch_request_mark(JSRuntime *rt, JSValueConst val,
    JS_MarkFunc *mark_func)
{
    ngx_qjs_fetch_object_t  *object;

    object = JS_GetOpaque(val, NGX_QJS_CLASS_ID_FETCH_REQUEST);
    if (object != NULL) {
        JS_MarkValue(rt, object->header_value, mark_func);
        JS_MarkValue(rt, object->body_value, mark_func);
    }
}


static void
ngx_qjs_fetch_request_finalizer(JSRuntime *rt, JSValue val)
{
    ngx_qjs_fetch_object_t  *object;

    object = JS_GetOpaque(val, NGX_QJS_CLASS_ID_FETCH_REQUEST);
    if (object == NULL) {
        return;
    }

    ngx_qjs_fetch_request_free(rt, object);
}


static void
ngx_qjs_fetch_request_free(JSRuntime *rt, ngx_qjs_fetch_object_t *object)
{
    ngx_js_request_t  *request;

    request = object->data;
    js_free_rt(rt, request->url.data);
    if (request->method.data != request->m) {
        js_free_rt(rt, request->method.data);
    }

    JS_FreeValueRT(rt, object->header_value);
    JS_FreeValueRT(rt, object->body_value);
    js_free_rt(rt, request);
    js_free_rt(rt, object);
}


static JSValue
ngx_qjs_ext_fetch_response_status(JSContext *cx, JSValueConst this_val)
{
    ngx_js_response_t  *response;

    response = ngx_qjs_fetch_object_data(cx, this_val,
                                         NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (response == NULL) {
        return JS_UNDEFINED;
    }

    return JS_NewUint32(cx, response->code);
}


static JSValue
ngx_qjs_ext_fetch_response_status_text(JSContext *cx, JSValueConst this_val)
{
    ngx_js_response_t  *response;

    response = ngx_qjs_fetch_object_data(cx, this_val,
                                         NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (response == NULL) {
        return JS_UNDEFINED;
    }

    return qjs_string_create(cx, response->status_text.data,
                             response->status_text.len);
}


static JSValue
ngx_qjs_ext_fetch_response_ok(JSContext *cx, JSValueConst this_val)
{
    ngx_js_response_t  *response;

    response = ngx_qjs_fetch_object_data(cx, this_val,
                                         NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (response == NULL) {
        return JS_UNDEFINED;
    }

    return JS_NewBool(cx, response->code >= 200 && response->code < 300);
}


static JSValue
ngx_qjs_ext_fetch_response_body_used(JSContext *cx, JSValueConst this_val)
{
    ngx_js_response_t  *response;

    response = ngx_qjs_fetch_object_data(cx, this_val,
                                         NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (response == NULL) {
        return JS_UNDEFINED;
    }

    return JS_NewBool(cx, response->body_used);
}


static JSValue
ngx_qjs_ext_fetch_response_headers(JSContext *cx, JSValueConst this_val)
{
    ngx_qjs_fetch_object_t  *object;

    object = JS_GetOpaque2(cx, this_val, NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (object == NULL) {
        return JS_UNDEFINED;
    }

    return JS_DupValue(cx, object->header_value);
}


static JSValue
ngx_qjs_ext_fetch_response_type(JSContext *cx, JSValueConst this_val)
{
    ngx_js_response_t  *response;

    response = ngx_qjs_fetch_object_data(cx, this_val,
                                         NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (response == NULL) {
        return JS_UNDEFINED;
    }

    return JS_NewString(cx, "basic");
}


static JSValue
ngx_qjs_ext_fetch_response_body(JSContext *cx, JSValueConst this_val,
    int argc, JSValueConst *argv, int magic)
{
    u_char             *p;
    int64_t             size;
    JSValue             result;
    njs_int_t           ret;
    njs_str_t           string;
    ngx_js_response_t  *response;

    response = ngx_qjs_fetch_object_data(cx, this_val,
                                         NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (response == NULL) {
        return JS_UNDEFINED;
    }

    if (response->body_used) {
        return JS_ThrowTypeError(cx, "body stream already read");
    }

    response->body_used = 1;

    switch (magic) {
    case NGX_JS_BODY_TEXT:
        result = qjs_string_create_chb(cx, &response->chain);
        njs_chb_init(&response->chain, JS_GetRuntime(cx),
                     qjs_chb_rt_alloc, qjs_chb_rt_free);
        if (JS_IsException(result)) {
            return JS_EXCEPTION;
        }

        break;

    case NGX_JS_BODY_ARRAY_BUFFER:
        size = njs_chb_size(&response->chain);
        if (size < 0) {
            return JS_ThrowOutOfMemory(cx);
        }

        p = js_malloc(cx, njs_max(size, 1));
        if (p == NULL) {
            return JS_EXCEPTION;
        }

        njs_chb_join_to(&response->chain, p);
        njs_chb_destroy(&response->chain);
        njs_chb_init(&response->chain, JS_GetRuntime(cx),
                     qjs_chb_rt_alloc, qjs_chb_rt_free);

        result = qjs_array_buffer_adopt(cx, p, size);
        if (JS_IsException(result)) {
            js_free(cx, p);
        }

        break;

    case NGX_JS_BODY_JSON:
    default:
        /* 'string.start' must be zero terminated. */
        njs_chb_append_literal(&response->chain, "\0");
        ret = njs_chb_join(&response->chain, &string);
        if (ret != NJS_OK) {
            return JS_ThrowOutOfMemory(cx);
        }

        result = JS_ParseJSON(cx, (char *) string.start, string.length - 1,
                              "<input>");

        njs_chb_destroy(&response->chain);
        response->chain.free(response->chain.pool, string.start);
        njs_chb_init(&response->chain, JS_GetRuntime(cx),
                     qjs_chb_rt_alloc, qjs_chb_rt_free);
    }

    return qjs_promise_result(cx, result);
}


static JSValue
ngx_qjs_ext_fetch_response_redirected(JSContext *cx, JSValueConst this_val)
{
    ngx_js_response_t  *response;

    response = ngx_qjs_fetch_object_data(cx, this_val,
                                         NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (response == NULL) {
        return JS_UNDEFINED;
    }

    return JS_NewBool(cx, 0);
}


static JSValue
ngx_qjs_ext_fetch_response_field(JSContext *cx, JSValueConst this_val, int magic)
{
    ngx_str_t          *field;
    ngx_js_response_t  *response;

    response = ngx_qjs_fetch_object_data(cx, this_val,
                                         NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (response == NULL) {
        return JS_UNDEFINED;
    }

    field = (ngx_str_t *) ((u_char *) response + magic);

    return qjs_string_create(cx, field->data, field->len);
}


static void
ngx_qjs_fetch_response_mark(JSRuntime *rt, JSValueConst val,
    JS_MarkFunc *mark_func)
{
    ngx_qjs_fetch_object_t  *object;

    object = JS_GetOpaque(val, NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (object != NULL) {
        JS_MarkValue(rt, object->header_value, mark_func);
    }
}


static void
ngx_qjs_fetch_response_finalizer(JSRuntime *rt, JSValue val)
{
    ngx_qjs_fetch_object_t  *object;

    object = JS_GetOpaque(val, NGX_QJS_CLASS_ID_FETCH_RESPONSE);
    if (object == NULL) {
        return;
    }

    ngx_qjs_fetch_response_free(rt, object);
}


static void
ngx_qjs_fetch_response_free(JSRuntime *rt, ngx_qjs_fetch_object_t *object)
{
    ngx_js_response_t  *response;

    response = object->data;
    njs_chb_destroy(&response->chain);
    js_free_rt(rt, response->url.data);
    js_free_rt(rt, response->status_text.data);
    JS_FreeValueRT(rt, object->header_value);
    js_free_rt(rt, response);
    js_free_rt(rt, object);
}


static JSValue
ngx_qjs_fetch_flag(JSContext *cx, const ngx_qjs_entry_t *entries,
    ngx_int_t value)
{
    const ngx_qjs_entry_t  *e;

    for (e = entries; e->name.len != 0; e++) {
        if (e->value == value) {
            return qjs_string_create(cx, e->name.data, e->name.len);
        }
    }

    return JS_ThrowInternalError(cx, "unknown fetch flag: %i", (int) value);
}


static ngx_int_t
ngx_qjs_fetch_flag_set(JSContext *cx, const ngx_qjs_entry_t *entries,
     JSValue object, const char *prop)
{
    JSValue                value;
    ngx_str_t              flag;
    const ngx_qjs_entry_t  *e;

    value = JS_GetPropertyStr(cx, object, prop);
    if (JS_IsException(value)) {
        return NGX_ERROR;
    }

    if (JS_IsUndefined(value)) {
        return entries[0].value;
    }

    flag.data = (u_char *) JS_ToCStringLen(cx, &flag.len, value);
    JS_FreeValue(cx, value);
    if (flag.data == NULL) {
        return NGX_ERROR;
    }

    for (e = entries; e->name.len != 0; e++) {
        if (flag.len == e->name.len
            && ngx_strncasecmp(e->name.data, flag.data, flag.len) == 0)
        {
            JS_FreeCString(cx, (const char *) flag.data);
            return e->value;
        }
    }

    JS_ThrowTypeError(cx, "unknown %s type: %.*s", prop,
                      (int) flag.len, flag.data);

    JS_FreeCString(cx, (const char *) flag.data);

    return NGX_ERROR;
}


static JSModuleDef *
ngx_qjs_fetch_init(JSContext *cx, const char *name)
{
    int      i, class_id;
    JSValue  global_obj, proto, class;

    static const JSClassDef  *const classes[] = {
        &ngx_qjs_fetch_headers_class,
        &ngx_qjs_fetch_request_class,
        &ngx_qjs_fetch_response_class,
        NULL
    };

    static JSCFunction  *ctors[] = {
        ngx_qjs_fetch_headers_ctor,
        ngx_qjs_fetch_request_ctor,
        ngx_qjs_fetch_response_ctor,
        NULL
    };

    static const JSCFunctionListEntry *const  protos[] = {
        ngx_qjs_ext_fetch_headers_proto,
        ngx_qjs_ext_fetch_request_proto,
        ngx_qjs_ext_fetch_response_proto,
        NULL
    };

    static const uint8_t  proto_sizes[] = {
        njs_nitems(ngx_qjs_ext_fetch_headers_proto),
        njs_nitems(ngx_qjs_ext_fetch_request_proto),
        njs_nitems(ngx_qjs_ext_fetch_response_proto),
        0
    };

    global_obj = JS_GetGlobalObject(cx);

    for (i = 0; classes[i] != NULL; i++) {
        class_id = NGX_QJS_CLASS_ID_FETCH_HEADERS + i;

        if (JS_NewClass(JS_GetRuntime(cx), class_id, classes[i]) < 0) {
            return NULL;
        }

        proto = JS_NewObject(cx);
        if (JS_IsException(proto)) {
            JS_FreeValue(cx, global_obj);
            return NULL;
        }

        JS_SetPropertyFunctionList(cx, proto, protos[i], proto_sizes[i]);

        class = JS_NewCFunction2(cx, ctors[i], classes[i]->class_name, 2,
                                 JS_CFUNC_constructor, 0);
        if (JS_IsException(class)) {
            JS_FreeValue(cx, proto);
            JS_FreeValue(cx, global_obj);
            return NULL;
        }

        JS_SetConstructor(cx, class, proto);
        JS_SetClassProto(cx, class_id, proto);

        if (JS_SetPropertyStr(cx, global_obj, classes[i]->class_name, class)
            < 0)
        {
            JS_FreeValue(cx, proto);
            JS_FreeValue(cx, global_obj);
            return NULL;
        }
    }

    JS_FreeValue(cx, global_obj);

    return JS_NewCModule(cx, name, NULL);
}
