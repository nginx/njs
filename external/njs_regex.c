
/*
 * Copyright (C) Igor Sysoev
 * Copyright (C) Dmitry Volyntsev
 * Copyright (C) NGINX, Inc.
 */


#include <njs_main.h>

#ifdef NJS_HAVE_PCRE2

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>


static const u_char* njs_regex_pcre2_error(int errcode, u_char buffer[128]);

#else

#include <pcre.h>


static void *njs_pcre_malloc(size_t size);
static void njs_pcre_free(void *p);


static njs_regex_generic_ctx_t  *regex_context;

#endif


njs_regex_generic_ctx_t *
njs_regex_generic_ctx_create(njs_pcre_malloc_t private_malloc,
    njs_pcre_free_t private_free, void *memory_data)
{
#ifdef NJS_HAVE_PCRE2

    return pcre2_general_context_create(private_malloc, private_free,
                                        memory_data);
#else

    njs_regex_generic_ctx_t  *ctx;

    ctx = private_malloc(sizeof(njs_regex_generic_ctx_t), memory_data);

    if (njs_fast_path(ctx != NULL)) {
        ctx->private_malloc = private_malloc;
        ctx->private_free = private_free;
        ctx->memory_data = memory_data;
    }

    return ctx;

#endif
}


njs_regex_compile_ctx_t *
njs_regex_compile_ctx_create(njs_regex_generic_ctx_t *ctx)
{
#ifdef NJS_HAVE_PCRE2
    pcre2_compile_context  *cc;

    cc = pcre2_compile_context_create(ctx);

#ifdef PCRE2_EXTRA_ALLOW_SURROGATE_ESCAPES
    if (njs_fast_path(cc != NULL)) {
        /* Workaround for surrogate pairs in regular expressions
         *
         * This option is needed because njs, unlike the standard ECMAScript,
         * stores and processes strings in UTF-8 encoding.
         * PCRE2 does not support surrogate pairs by default when it
         * is compiled for UTF-8 only strings. But many polyfills
         * and transpilers use such surrogate pairs expressions.
         */
        pcre2_set_compile_extra_options(cc,
                                        PCRE2_EXTRA_ALLOW_SURROGATE_ESCAPES);
    }
#endif

    return cc;

#else

    return ctx;

#endif
}



njs_inline njs_bool_t
njs_regex_is_identity_escape(u_char c, njs_bool_t in_class, u_char next)
{
    if (c >= 'A' && c <= 'Z') {
        switch (c) {
        case 'B':
            return in_class;

        case 'D':
        case 'S':
        case 'W':
            return 0;

        default:
            return 1;
        }
    }

    if (c >= 'a' && c <= 'z') {
        switch (c) {
        case 'k':
            return in_class || next != '<';

        case 'b':
        case 'c':
        case 'd':
        case 'f':
        case 'n':
        case 'r':
        case 's':
        case 't':
        case 'u':
        case 'v':
        case 'w':
        case 'x':
            return 0;

        default:
            return 1;
        }
    }

    return 0;
}


njs_inline njs_bool_t
njs_regex_is_hex_digit(u_char c)
{
    return (c >= '0' && c <= '9')
           || (c >= 'A' && c <= 'F')
           || (c >= 'a' && c <= 'f');
}


/*
 * JavaScript quantifiers are "{m}", "{m,}", and "{m,n}" with no
 * whitespace.  Anything else, including "{,n}" and "{ 1, 2 }", is literal.
 * PCRE2 10.43 and later treats spaces and tabs inside braces as quantifiers.
 */
njs_inline njs_bool_t
njs_regex_is_js_quantifier(u_char *p, u_char *end)
{
    if (p >= end || *p != '{') {
        return 0;
    }

    p++;

    if (p >= end || *p < '0' || *p > '9') {
        return 0;
    }

    do {
        p++;
    } while (p < end && *p >= '0' && *p <= '9');

    if (p < end && *p == ',') {
        p++;

        while (p < end && *p >= '0' && *p <= '9') {
            p++;
        }
    }

    return p < end && *p == '}';
}


njs_int_t
njs_regex_escape(njs_mp_t *mp, njs_str_t *text)
{
    u_char      c, next, *p, *last, *start, *end, buf[4];
    njs_chb_t   chain;
    njs_int_t   ret;
    njs_bool_t  in;

    /*
     * Translate valid JavaScript RegExp constructs that PCRE/PCRE2
     * either rejects or interprets differently.
     */

    start = text->start;
    end = text->start + text->length;

    in = 0;
    last = start;

    NJS_CHB_MP_INIT(&chain, mp);

    for (p = start; p < end; p++) {
        switch (*p) {
        case '\0':
            /* Raw NUL truncates pattern strings in PCRE: '\0' -> "\x00". */
            njs_chb_append(&chain, last, p - last);
            njs_chb_append_literal(&chain, "\\x00");
            last = p + 1;
            break;

        case '[':
            if (!in) {
                if (p + 1 < end && p[1] == ']') {
#ifdef NJS_HAVE_PCRE2
                    /* Empty class "[]" matches nothing: "[]" -> "(?!)". */
                    njs_chb_append(&chain, last, p - last);
                    njs_chb_append_literal(&chain, "(?!)");
                    last = p + 2;
#endif
                    p += 1;
                    break;

                } else if (p + 2 < end && p[1] == '^' && p[2] == ']') {
#ifdef NJS_HAVE_PCRE2
                    /* "[^]" matches any char including LF: "[^]" -> "[\s\S]". */
                    njs_chb_append(&chain, last, p - last);
                    njs_chb_append_literal(&chain, "[\\s\\S]");
                    last = p + 3;
#endif
                    p += 2;
                    break;
                }

                in = 1;
            }

            if (p + 1 < end
                && (p[1] == ':' || p[1] == '=' || p[1] == '.'))
            {
                /* Disable PCRE POSIX classes ([:...:], [=...=], [....]). */
                njs_chb_append(&chain, last, p + 1 - last);
                njs_chb_append_literal(&chain, "\\");
                last = p + 1;
            }

            break;

        case ']':
            if (in) {
                in = 0;

            } else {
#ifndef NJS_HAVE_PCRE2
                /* PCRE_JAVASCRIPT_COMPAT rejects lone ']': ']' -> "\]". */
                njs_chb_append(&chain, last, p - last);
                njs_chb_append_literal(&chain, "\\]");
                last = p + 1;
#endif
            }

            break;

        case '{':
            if (!in && !njs_regex_is_js_quantifier(p, end)) {
                njs_chb_append(&chain, last, p - last);
                njs_chb_append_literal(&chain, "\\{");
                last = p + 1;
            }

            break;

        case '\\':
            if (p + 1 == end) {
                break;
            }

            c = p[1];
            next = (p + 2 < end) ? p[2] : '\0';

            if (c == '\0') {
                /* Escaped NUL "\\\0" -> "\x00". */
                njs_chb_append(&chain, last, p - last);
                njs_chb_append_literal(&chain, "\\x00");
                p += 1;
                last = p + 1;

            } else if (c == 'v') {
                /* PCRE "\v" matches all vertical whitespace: "\v" -> "\x0b". */
                njs_chb_append(&chain, last, p - last);
                njs_chb_append_literal(&chain, "\\x0b");
                p += 1;
                last = p + 1;

            } else if (c == 'c') {
                if ((next >= 'A' && next <= 'Z')
                    || (next >= 'a' && next <= 'z')
                    || (in && next == '_'))
                {
                    p += 2;

                } else if (in && (next >= '0' && next <= '9')) {
                    /* Annex B ClassControlLetter "\c0".."\c9" -> "\cP".."\cY". */
                    njs_chb_append(&chain, last, p - last);
                    buf[0] = '\\';
                    buf[1] = 'c';
                    buf[2] = next + 0x20;
                    njs_chb_append(&chain, buf, 3);
                    p += 2;
                    last = p + 1;

                } else {
                    /* Annex B invalid "\c" is literal "\\c". */
                    njs_chb_append(&chain, last, p - last);
                    njs_chb_append_literal(&chain, "\\\\c");
                    p += 1;
                    last = p + 1;
                }

            } else if (njs_regex_is_identity_escape(c, in, next)) {
                /*
                 * Strip '\' from a JavaScript identity escape (\C, \Q, ...).
                 * A bare hex digit would finish a preceding \x or \u escape
                 * (\x\A1 -> \xA1), so write those letters as \xHH.
                 */
                njs_chb_append(&chain, last, p - last);

                if (njs_regex_is_hex_digit(c)) {
                    buf[0] = '\\';
                    buf[1] = 'x';
                    buf[2] = (c >> 4) + ((c >> 4) < 10 ? '0' : 'a' - 10);
                    buf[3] = (c & 0x0f) + ((c & 0x0f) < 10 ? '0' : 'a' - 10);
                    njs_chb_append(&chain, buf, 4);
                    p += 1;
                    last = p + 1;

                } else {
                    p += 1;
                    last = p;
                }

            } else {
                p += 1;
            }

            break;
        }
    }

    if (last == start) {
        return NJS_OK;
    }

    njs_chb_append(&chain, last, end - last);
    njs_chb_append0(&chain, "\0", 1);

    ret = njs_chb_join(&chain, text);
    njs_chb_destroy(&chain);

    if (njs_slow_path(ret != NJS_OK)) {
        return NJS_ERROR;
    }

    text->length--;

    return NJS_OK;
}


njs_int_t
njs_regex_compile(njs_regex_t *regex, u_char *source, size_t len,
    njs_regex_flags_t flags, njs_regex_compile_ctx_t *cctx, njs_trace_t *trace)
{
#ifdef NJS_HAVE_PCRE2

    int         ret;
    u_char      *error;
    size_t      erroff;
    njs_uint_t  options;
    u_char      errstr[128];

    options = PCRE2_ALT_BSUX | PCRE2_MATCH_UNSET_BACKREF;

#ifdef PCRE2_NEVER_BACKSLASH_C
    options |= PCRE2_NEVER_BACKSLASH_C;
#endif

    if ((flags & NJS_REGEX_IGNORE_CASE)) {
         options |= PCRE2_CASELESS;
    }

    if ((flags & NJS_REGEX_MULTILINE)) {
         options |= PCRE2_MULTILINE;
    }

    if ((flags & NJS_REGEX_STICKY)) {
         options |= PCRE2_ANCHORED;
    }

    if ((flags & NJS_REGEX_UTF8)) {
         options |= PCRE2_UTF;
    }

    regex->code = pcre2_compile(source, len, options, &ret, &erroff, cctx);

    if (njs_slow_path(regex->code == NULL)) {
        error = &source[erroff];

        njs_alert(trace, NJS_LEVEL_ERROR,
                  "pcre_compile2(\"%s\") failed: %s at \"%s\"",
                  source, njs_regex_pcre2_error(ret, errstr), error);

        return NJS_DECLINED;
    }

    ret = pcre2_pattern_info(regex->code, PCRE2_INFO_CAPTURECOUNT,
                             &regex->ncaptures);

    if (njs_slow_path(ret < 0)) {
        njs_alert(trace, NJS_LEVEL_ERROR,
               "pcre2_pattern_info(\"%s\", PCRE2_INFO_CAPTURECOUNT) failed: %s",
               source, njs_regex_pcre2_error(ret, errstr));

        return NJS_ERROR;
    }

    ret = pcre2_pattern_info(regex->code, PCRE2_INFO_BACKREFMAX,
                             &regex->backrefmax);

    if (njs_slow_path(ret < 0)) {
        njs_alert(trace, NJS_LEVEL_ERROR,
                 "pcre2_pattern_info(\"%s\", PCRE2_INFO_BACKREFMAX) failed: %s",
                 source, njs_regex_pcre2_error(ret, errstr));

        return NJS_ERROR;
    }

    /* Reserve additional elements for the first "$0" capture. */
    regex->ncaptures++;

    if (regex->ncaptures > 1) {
        ret = pcre2_pattern_info(regex->code, PCRE2_INFO_NAMECOUNT,
                                 &regex->nentries);

        if (njs_slow_path(ret < 0)) {
            njs_alert(trace, NJS_LEVEL_ERROR,
                  "pcre2_pattern_info(\"%s\", PCRE2_INFO_NAMECOUNT) failed: %s",
                   source, njs_regex_pcre2_error(ret, errstr));

            return NJS_ERROR;
        }

        if (regex->nentries != 0) {
            ret = pcre2_pattern_info(regex->code, PCRE2_INFO_NAMEENTRYSIZE,
                                     &regex->entry_size);

            if (njs_slow_path(ret < 0)) {
                njs_alert(trace, NJS_LEVEL_ERROR,
                          "pcre2_pattern_info(\"%s\", PCRE2_INFO_NAMEENTRYSIZE)"
                          " failed: %s", source,
                          njs_regex_pcre2_error(ret, errstr));

                return NJS_ERROR;
            }

            ret = pcre2_pattern_info(regex->code, PCRE2_INFO_NAMETABLE,
                                     &regex->entries);

            if (njs_slow_path(ret < 0)) {
                njs_alert(trace, NJS_LEVEL_ERROR,
                          "pcre2_pattern_info(\"%s\", PCRE2_INFO_NAMETABLE) "
                          "failed: %s", source,
                          njs_regex_pcre2_error(ret, errstr));

                return NJS_ERROR;
            }
        }
    }

    return NJS_OK;

#else

    int                      ret, err, erroff;
    char                     *pattern, *error;
    void                     *(*saved_malloc)(size_t size);
    void                     (*saved_free)(void *p);
    njs_uint_t               options;
    const char               *errstr;
    njs_regex_generic_ctx_t  *ctx;

    ctx = cctx;

    ret = NJS_ERROR;

    saved_malloc = pcre_malloc;
    pcre_malloc = njs_pcre_malloc;
    saved_free = pcre_free;
    pcre_free = njs_pcre_free;
    regex_context = ctx;

#ifdef PCRE_JAVASCRIPT_COMPAT
    /* JavaScript compatibility has been introduced in PCRE-7.7. */
    options = PCRE_JAVASCRIPT_COMPAT;
#else
    options = 0;
#endif

    if ((flags & NJS_REGEX_IGNORE_CASE)) {
         options |= PCRE_CASELESS;
    }

    if ((flags & NJS_REGEX_MULTILINE)) {
         options |= PCRE_MULTILINE;
    }

    if ((flags & NJS_REGEX_STICKY)) {
         options |= PCRE_ANCHORED;
    }

    if ((flags & NJS_REGEX_UTF8)) {
         options |= PCRE_UTF8;
    }

    pattern = (char *) source;

    regex->code = pcre_compile(pattern, options, &errstr, &erroff, NULL);

    if (njs_slow_path(regex->code == NULL)) {
        error = pattern + erroff;

        if (*error != '\0') {
            njs_alert(trace, NJS_LEVEL_ERROR,
                      "pcre_compile(\"%s\") failed: %s at \"%s\"",
                      pattern, errstr, error);

        } else {
            njs_alert(trace, NJS_LEVEL_ERROR,
                      "pcre_compile(\"%s\") failed: %s", pattern, errstr);
        }

        ret = NJS_DECLINED;

        goto done;
    }

    regex->extra = pcre_study(regex->code, 0, &errstr);

    if (njs_slow_path(errstr != NULL)) {
        njs_alert(trace, NJS_LEVEL_WARN,
                  "pcre_study(\"%s\") failed: %s", pattern, errstr);
    }

    err = pcre_fullinfo(regex->code, NULL, PCRE_INFO_CAPTURECOUNT,
                        &regex->ncaptures);

    if (njs_slow_path(err < 0)) {
        njs_alert(trace, NJS_LEVEL_ERROR,
                  "pcre_fullinfo(\"%s\", PCRE_INFO_CAPTURECOUNT) failed: %d",
                  pattern, err);

        goto done;
    }

    err = pcre_fullinfo(regex->code, NULL, PCRE_INFO_BACKREFMAX,
                        &regex->backrefmax);

    if (njs_slow_path(err < 0)) {
        njs_alert(trace, NJS_LEVEL_ERROR,
                  "pcre_fullinfo(\"%s\", PCRE_INFO_BACKREFMAX) failed: %d",
                  pattern, err);

        goto done;
    }

    /* Reserve additional elements for the first "$0" capture. */
    regex->ncaptures++;

    if (regex->ncaptures > 1) {
        err = pcre_fullinfo(regex->code, NULL, PCRE_INFO_NAMECOUNT,
                            &regex->nentries);

        if (njs_slow_path(err < 0)) {
            njs_alert(trace, NJS_LEVEL_ERROR,
                      "pcre_fullinfo(\"%s\", PCRE_INFO_NAMECOUNT) failed: %d",
                      pattern, err);

            goto done;
        }

        if (regex->nentries != 0) {
            err = pcre_fullinfo(regex->code, NULL, PCRE_INFO_NAMEENTRYSIZE,
                                &regex->entry_size);

            if (njs_slow_path(err < 0)) {
                njs_alert(trace, NJS_LEVEL_ERROR, "pcre_fullinfo(\"%s\", "
                          "PCRE_INFO_NAMEENTRYSIZE) failed: %d", pattern, err);

                goto done;
            }

            err = pcre_fullinfo(regex->code, NULL, PCRE_INFO_NAMETABLE,
                                &regex->entries);

            if (njs_slow_path(err < 0)) {
                njs_alert(trace, NJS_LEVEL_ERROR, "pcre_fullinfo(\"%s\", "
                          "PCRE_INFO_NAMETABLE) failed: %d", pattern, err);

                goto done;
            }
        }
    }

    ret = NJS_OK;

done:

    pcre_malloc = saved_malloc;
    pcre_free = saved_free;
    regex_context = NULL;

    return ret;

#endif
}


njs_bool_t
njs_regex_is_valid(njs_regex_t *regex)
{
    return (regex->code != NULL);
}


njs_int_t
njs_regex_named_capture(njs_regex_t *regex, njs_str_t *name, int n,
    uint32_t *capture)
{
    u_char  *entry;

    if (name == NULL) {
        return regex->nentries;
    }

    if (n >= regex->nentries) {
        return NJS_ERROR;
    }

    entry = regex->entries + regex->entry_size * n;

    name->start = entry + 2;
    name->length = njs_strlen(name->start);

    *capture = (entry[0] << 8) + entry[1];

    return NJS_OK;
}


njs_regex_match_data_t *
njs_regex_match_data(njs_regex_t *regex, njs_regex_generic_ctx_t *ctx)
{
#ifdef NJS_HAVE_PCRE2

    if (regex != NULL) {
        return pcre2_match_data_create_from_pattern(regex->code, ctx);
    }

    return pcre2_match_data_create(0, ctx);

#else

    size_t                  size;
    njs_uint_t              ncaptures;
    njs_regex_match_data_t  *match_data;

    if (regex != NULL) {
        ncaptures = regex->ncaptures - 1;

    } else {
        ncaptures = 0;
    }

    /* Each capture is stored in 3 "int" vector elements. */
    ncaptures *= 3;
    size = sizeof(njs_regex_match_data_t) + ncaptures * sizeof(int);

    match_data = ctx->private_malloc(size, ctx->memory_data);

    if (njs_fast_path(match_data != NULL)) {
        match_data->ncaptures = ncaptures + 3;
    }

    return match_data;

#endif
}


void
njs_regex_match_data_free(njs_regex_match_data_t *match_data,
    njs_regex_generic_ctx_t *ctx)
{
#ifdef NJS_HAVE_PCRE2

    pcre2_match_data_free(match_data);

#else

    ctx->private_free(match_data, ctx->memory_data);

#endif
}


njs_int_t
njs_regex_match(njs_regex_t *regex, const u_char *subject, size_t off,
    size_t len, njs_regex_match_data_t *match_data, njs_trace_t *trace)
{
#ifdef NJS_HAVE_PCRE2

    int     ret;
    u_char  errstr[128];

    ret = pcre2_match(regex->code, subject, len, off, 0, match_data, NULL);

    if (ret < 0) {
        if (ret == PCRE2_ERROR_NOMATCH) {
            return NJS_DECLINED;
        }

        njs_alert(trace, NJS_LEVEL_ERROR, "pcre2_match() failed: %s",
                  njs_regex_pcre2_error(ret, errstr));
        return NJS_ERROR;
    }

    return ret;

#else

    int  ret;

    ret = pcre_exec(regex->code, regex->extra, (const char *) subject, len,
                    off, 0, match_data->captures, match_data->ncaptures);

    if (ret <= PCRE_ERROR_NOMATCH) {
        if (ret == PCRE_ERROR_NOMATCH) {
            return NJS_DECLINED;
        }

        njs_alert(trace, NJS_LEVEL_ERROR, "pcre_exec() failed: %d", ret);
        return NJS_ERROR;
    }

    return ret;

#endif
}


size_t
njs_regex_capture(njs_regex_match_data_t *match_data, njs_uint_t n)
{
#ifdef NJS_HAVE_PCRE2

    size_t  c;

    c = pcre2_get_ovector_pointer(match_data)[n];

    if (c == PCRE2_UNSET) {
        return NJS_REGEX_UNSET;
    }

    return c;

#else

    return match_data->captures[n];

#endif
}

#ifdef NJS_HAVE_PCRE2

static const u_char *
njs_regex_pcre2_error(int errcode, u_char buffer[128])
{
    pcre2_get_error_message(errcode, buffer, 128);

    return buffer;
}

#else

static void *
njs_pcre_malloc(size_t size)
{
    return regex_context->private_malloc(size, regex_context->memory_data);
}


static void
njs_pcre_free(void *p)
{
    regex_context->private_free(p, regex_context->memory_data);
}

#endif

