
/*
 * Copyright (C) Dmitry Volyntsev
 * Copyright (C) hongzhidao
 * Copyright (C) Antoine Bonavita
 * Copyright (C) NGINX, Inc.
 */


#ifndef _NGX_JS_HTTP_H_INCLUDED_
#define _NGX_JS_HTTP_H_INCLUDED_


#define NGX_JS_HOST_MAX_LEN        256
#define NGX_JS_HTTP_DEFAULT_PORT   80
#define NGX_JS_HTTPS_DEFAULT_PORT  443

#define ngx_js_https(u) ((u)->default_port == NGX_JS_HTTPS_DEFAULT_PORT)


typedef struct ngx_js_http_s  ngx_js_http_t;

typedef struct {
    ngx_uint_t                     state;
    unsigned                       http_major:16;
    unsigned                       http_minor:16;
    ngx_uint_t                     http_version;
    ngx_uint_t                     code;
    u_char                        *status_text;
    u_char                        *status_text_end;
    ngx_uint_t                     count;

    u_char                        *header_name_start;
    u_char                        *header_name_end;
    u_char                        *header_start;
    u_char                        *header_end;
} ngx_js_http_parse_t;


typedef struct {
    u_char                        *pos;
    uint64_t                       chunk_size;
    uint8_t                        state;
    uint8_t                        last;
} ngx_js_http_chunk_parse_t;


typedef struct ngx_js_tb_elt_s  ngx_js_tb_elt_t;

struct ngx_js_tb_elt_s {
    ngx_uint_t        hash;
    ngx_str_t         key;
    ngx_str_t         value;
    ngx_js_tb_elt_t  *next;
};


typedef struct {
    enum {
        GUARD_NONE = 0,
        GUARD_REQUEST,
        GUARD_IMMUTABLE,
        GUARD_RESPONSE,
    }                              guard;
    ngx_list_t                     header_list;
} ngx_js_headers_t;


typedef enum {
    NGX_JS_HEADERS_OK = 0,
    NGX_JS_HEADERS_INVALID_NAME,
    NGX_JS_HEADERS_INVALID_VALUE,
    NGX_JS_HEADERS_IMMUTABLE,
    NGX_JS_HEADERS_NOMEM,
} ngx_js_headers_rc_t;


typedef struct {
    enum {
        CACHE_MODE_DEFAULT = 0,
        CACHE_MODE_NO_STORE,
        CACHE_MODE_RELOAD,
        CACHE_MODE_NO_CACHE,
        CACHE_MODE_FORCE_CACHE,
        CACHE_MODE_ONLY_IF_CACHED,
    }                              cache_mode;
    enum {
        CREDENTIALS_SAME_ORIGIN = 0,
        CREDENTIALS_INCLUDE,
        CREDENTIALS_OMIT,
    }                              credentials;
    enum {
        MODE_NO_CORS = 0,
        MODE_SAME_ORIGIN,
        MODE_CORS,
        MODE_NAVIGATE,
        MODE_WEBSOCKET,
    }                              mode;
    ngx_str_t                      url;
    ngx_str_t                      method;
    u_char                         m[8];
    uint8_t                        body_used;
    ngx_str_t                      body;
    ngx_js_headers_t              *headers;
    njs_opaque_value_t             header_value;
} ngx_js_request_t;


typedef struct {
    ngx_str_t                      url;
    ngx_int_t                      code;
    ngx_str_t                      status_text;
    uint8_t                        body_used;
    njs_chb_t                      chain;
    ngx_js_headers_t              *headers;
    njs_opaque_value_t             header_value;
} ngx_js_response_t;


struct ngx_js_http_s {
    ngx_log_t                     *log;
    ngx_pool_t                    *pool;

    ngx_resolver_ctx_t            *ctx;
    ngx_addr_t                     addr;
    ngx_addr_t                    *addrs;
    ngx_uint_t                     naddrs;
    ngx_uint_t                     naddr;
    ngx_str_t                      host;
    in_port_t                      port;
    in_port_t                      connect_port;

    ngx_peer_connection_t          peer;

    ngx_js_loc_conf_t             *conf;
    ngx_int_t                      buffer_size;
    ngx_int_t                      max_response_body_size;

    unsigned                       header_only:1;
    unsigned                       content_length:1;
    unsigned                       chunked:1;
    unsigned                       keepalive:1;
    unsigned                       response_started:1;
    unsigned                       reusable:1;
    unsigned                       body:3;
    off_t                          content_length_n;

#if (NGX_SSL)
    ngx_ssl_t                     *ssl;
    njs_bool_t                     ssl_verify;
#endif

    ngx_buf_t                     *buffer;
    ngx_buf_t                     *send_buf;
    ngx_buf_t                     *chunk;
    njs_chb_t                      chain;

    ngx_js_response_t              response;

    uint8_t                        done;
    ngx_js_http_parse_t            http_parse;
    ngx_js_http_chunk_parse_t      http_chunk_parse;
    ngx_int_t                    (*process)(ngx_js_http_t *http);
    ngx_int_t                    (*append_headers)(ngx_js_http_t *http,
                                                   ngx_js_headers_t *headers,
                                                   u_char *name, size_t len,
                                                   u_char *value, size_t vlen);
    void                         (*ready_handler)(ngx_js_http_t *http);
    void                         (*error_handler)(ngx_js_http_t *http,
                                                  const char *err);

    struct {
        enum {
            HTTP_STATE_DIRECT = 0,
            HTTP_STATE_PROXY_CONNECT_PENDING,
            HTTP_STATE_PROXY_TUNNEL_READY,
            HTTP_STATE_ORIGIN_REQUEST_SENT
        }                          state;

        ngx_buf_t                 *pending;
#define ngx_js_http_proxy(http)  ((http)->proxy.url != NULL)
        ngx_url_t                 *url;
        ngx_str_t                  auth;
    } proxy;
};


ngx_resolver_ctx_t *ngx_js_http_resolve(ngx_js_http_t *http, ngx_resolver_t *r,
    ngx_str_t *host, ngx_msec_t timeout);
void ngx_js_http_connect(ngx_js_http_t *http);
void ngx_js_http_resolve_done(ngx_js_http_t *http);
void ngx_js_http_close_peer(ngx_js_http_t *http);
void ngx_js_http_trim(u_char **value, size_t *len,
    int trim_c0_control_or_space);
void ngx_js_http_trim_ows(u_char **value, size_t *len);
ngx_int_t ngx_js_check_header_name(u_char *name, size_t len);
ngx_int_t ngx_js_check_no_space_or_ctrl_chars(u_char *value, size_t len);
ngx_int_t ngx_js_check_header_value(u_char *value, size_t len);
const char *ngx_js_headers_error(ngx_js_headers_rc_t rc);
ngx_js_headers_rc_t ngx_js_headers_modify(ngx_pool_t *pool,
    ngx_js_headers_t *headers, u_char *name, size_t len, u_char *value,
    size_t vlen, njs_bool_t replace);
ngx_js_headers_rc_t ngx_js_headers_remove(ngx_js_headers_t *headers,
    u_char *name, size_t len);
njs_bool_t ngx_js_headers_has(ngx_js_headers_t *headers, u_char *name,
    size_t len);

ngx_buf_t *ngx_js_chain_to_buf(ngx_pool_t *pool, njs_chb_t *chain);

void ngx_js_fetch_build_request(ngx_js_http_t *http, ngx_js_request_t *request,
    ngx_str_t *path, ngx_url_t *u, njs_bool_t is_proxy);


#endif /* _NGX_JS_HTTP_H_INCLUDED_ */
