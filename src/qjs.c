
/*
 * Copyright (C) Dmitry Volyntsev
 * Copyright (C) F5, Inc.
 */

#include <qjs.h>
#include <njs.h> /* NJS_VERSION */

#include <sys/types.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>


typedef struct {
    njs_str_t       name;
    int             value;
} qjs_signal_entry_t;


typedef struct {
    JSValue         hooks[QJS_NJS_HOOK_MAX];
} qjs_njs_t;


typedef enum {
    QJS_ENCODING_UTF8,
} qjs_encoding_t;


typedef struct {
    qjs_encoding_t        encoding;
    int                   fatal;
    int                   ignore_bom;
    int                   bom_seen;
    int                   stream;

    njs_unicode_decode_t  ctx;
} qjs_text_decoder_t;


typedef struct {
    njs_str_t             name;
    qjs_encoding_t        encoding;
} qjs_encoding_label_t;


extern char  **environ;


static int qjs_add_intrinsic_btoa_atob(JSContext *cx, JSValueConst global);
static JSValue qjs_global_btoa(JSContext *ctx, JSValueConst this_val, int argc,
    JSValueConst *argv);
static JSValue qjs_global_atob(JSContext *ctx, JSValueConst this_val, int argc,
    JSValueConst *argv);

static int qjs_add_intrinsic_njs(JSContext *cx, JSValueConst global);
static qjs_njs_t *qjs_njs(JSContext *ctx);
static JSValue qjs_njs_on(JSContext *ctx, JSValueConst this_val, int argc,
    JSValueConst *argv);
static void qjs_njs_mark(JSRuntime *rt, JSValueConst val,
    JS_MarkFunc *mark_func);
static void qjs_njs_finalizer(JSRuntime *rt, JSValue val);
#ifdef NJS_HAVE_QUICKJS_CONTINUATION_DATA
static void qjs_continuation_mark(JSRuntime *rt, JSValueConst val,
    JS_MarkFunc *mark_func);
static void qjs_continuation_finalizer(JSRuntime *rt, JSValue val);
#endif

static JSValue qjs_process_env(JSContext *ctx, JSValueConst this_val);
static JSValue qjs_process_kill(JSContext *ctx, JSValueConst this_val,
    int argc, JSValueConst *argv);
static JSValue qjs_process_pid(JSContext *ctx, JSValueConst this_val);
static JSValue qjs_process_ppid(JSContext *ctx, JSValueConst this_val);

static int qjs_add_intrinsic_text_decoder(JSContext *cx, JSValueConst global);
static JSValue qjs_text_decoder_decode(JSContext *ctx, JSValueConst this_val,
    int argc, JSValueConst *argv);
static JSValue qjs_text_decoder_encoding(JSContext *ctx, JSValueConst this_val);
static JSValue qjs_text_decoder_fatal(JSContext *ctx, JSValueConst this_val);
static JSValue qjs_text_decoder_ignore_bom(JSContext *ctx,
    JSValueConst this_val);
static void qjs_text_decoder_finalizer(JSRuntime *rt, JSValue val);

static int qjs_add_intrinsic_text_encoder(JSContext *cx, JSValueConst global);
static JSValue qjs_text_encoder_encode(JSContext *ctx, JSValueConst this_val,
    int argc, JSValueConst *argv);
static JSValue qjs_text_encoder_encode_into(JSContext *ctx,
    JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue qjs_text_encoder_encoding(JSContext *ctx, JSValueConst this_val);


/* P1990 signals from `man 7 signal` are supported */
static qjs_signal_entry_t qjs_signals_table[] = {
    { njs_str("ABRT"), SIGABRT },
    { njs_str("ALRM"), SIGALRM },
    { njs_str("CHLD"), SIGCHLD },
    { njs_str("CONT"), SIGCONT },
    { njs_str("FPE"),  SIGFPE  },
    { njs_str("HUP"),  SIGHUP  },
    { njs_str("ILL"),  SIGILL  },
    { njs_str("INT"),  SIGINT  },
    { njs_str("KILL"), SIGKILL },
    { njs_str("PIPE"), SIGPIPE },
    { njs_str("QUIT"), SIGQUIT },
    { njs_str("SEGV"), SIGSEGV },
    { njs_str("STOP"), SIGSTOP },
    { njs_str("TSTP"), SIGTSTP },
    { njs_str("TERM"), SIGTERM },
    { njs_str("TTIN"), SIGTTIN },
    { njs_str("TTOU"), SIGTTOU },
    { njs_str("USR1"), SIGUSR1 },
    { njs_str("USR2"), SIGUSR2 },
    { njs_null_str, 0 }
};


static qjs_encoding_label_t  qjs_encoding_labels[] =
{
    { njs_str("utf-8"), QJS_ENCODING_UTF8 },
    { njs_str("utf8") , QJS_ENCODING_UTF8 },
    { njs_null_str, 0 }
};


static const JSCFunctionListEntry qjs_text_decoder_proto[] = {
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "TextDecoder",
                       JS_PROP_CONFIGURABLE),
    JS_CFUNC_DEF("decode", 1, qjs_text_decoder_decode),
    JS_CGETSET_DEF("encoding", qjs_text_decoder_encoding, NULL),
    JS_CGETSET_DEF("fatal", qjs_text_decoder_fatal, NULL),
    JS_CGETSET_DEF("ignoreBOM", qjs_text_decoder_ignore_bom, NULL),
};

static const JSCFunctionListEntry qjs_text_encoder_proto[] = {
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "TextEncoder",
                       JS_PROP_CONFIGURABLE),
    JS_CFUNC_DEF("encode", 1, qjs_text_encoder_encode),
    JS_CFUNC_DEF("encodeInto", 1, qjs_text_encoder_encode_into),
    JS_CGETSET_DEF("encoding", qjs_text_encoder_encoding, NULL),
};

static const JSCFunctionListEntry qjs_njs_proto[] = {
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "njs", JS_PROP_CONFIGURABLE),
    JS_PROP_STRING_DEF("version", NJS_VERSION, JS_PROP_C_W_E),
    JS_PROP_INT32_DEF("version_number", NJS_VERSION_NUMBER,
                      JS_PROP_C_W_E),
    JS_PROP_STRING_DEF("engine", "QuickJS", JS_PROP_C_W_E),
    JS_CFUNC_DEF("on", 2, qjs_njs_on),
};

static const JSCFunctionListEntry qjs_process_proto[] = {
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "process", JS_PROP_CONFIGURABLE),
    JS_CGETSET_DEF("env", qjs_process_env, NULL),
    JS_CFUNC_DEF("kill", 2, qjs_process_kill),
    JS_CGETSET_DEF("pid", qjs_process_pid, NULL),
    JS_CGETSET_DEF("ppid", qjs_process_ppid, NULL),
};


static JSClassDef qjs_njs_class = {
    "njs",
    .finalizer = qjs_njs_finalizer,
    .gc_mark = qjs_njs_mark,
};


static JSClassDef qjs_njs_object_class = {
    "njsObject",
    .finalizer = NULL,
};


#ifdef NJS_HAVE_QUICKJS_CONTINUATION_DATA
static JSClassDef qjs_continuation_class = {
    "njsContinuation",
    .finalizer = qjs_continuation_finalizer,
    .gc_mark = qjs_continuation_mark,
};
#endif


static JSClassDef qjs_text_decoder_class = {
    "TextDecoder",
    .finalizer = qjs_text_decoder_finalizer,
};


static int
qjs_add_intrinsic_btoa_atob(JSContext *cx, JSValueConst global)
{
    JSValue  func;

    func = JS_NewCFunction(cx, qjs_global_btoa, "btoa", 1);
    if (JS_IsException(func)) {
        return -1;
    }

    if (JS_SetPropertyStr(cx, global, "btoa", func) < 0) {
        return -1;
    }

    func = JS_NewCFunction(cx, qjs_global_atob, "atob", 1);
    if (JS_IsException(func)) {
        return -1;
    }

    return JS_SetPropertyStr(cx, global, "atob", func);
}


static JSValue
qjs_global_btoa(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    JSValue    ret;
    njs_str_t  str;

    str.start = (u_char *) JS_ToCStringLen(cx, &str.length, argv[0]);
    if (str.start == NULL) {
        return JS_EXCEPTION;
    }

    ret = qjs_string_btoa(cx, &str);

    JS_FreeCString(cx, (char *) str.start);

    return ret;
}


static JSValue
qjs_global_atob(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    JSValue    ret;
    njs_str_t  str;

    str.start = (u_char *) JS_ToCStringLen(cx, &str.length, argv[0]);
    if (str.start == NULL) {
        return JS_EXCEPTION;
    }

    ret = qjs_string_atob(cx, &str);

    JS_FreeCString(cx, (char *) str.start);

    return ret;
}


JSContext *
qjs_new_context(JSRuntime *rt, qjs_module_t **addons)
{
    int           ret;
    JSAtom        prop;
    JSValue       global_obj;
    JSContext     *ctx;
    qjs_module_t  **module;

    ctx = JS_NewContextRaw(rt);
    if (ctx == NULL) {
        return NULL;
    }

    global_obj = JS_UNDEFINED;

    JS_AddIntrinsicBaseObjects(ctx);
    JS_AddIntrinsicDate(ctx);
    JS_AddIntrinsicRegExp(ctx);
    JS_AddIntrinsicJSON(ctx);
    JS_AddIntrinsicProxy(ctx);
    JS_AddIntrinsicMapSet(ctx);
    JS_AddIntrinsicTypedArrays(ctx);
    JS_AddIntrinsicPromise(ctx);
#ifdef NJS_HAVE_QUICKJS_ADD_INTRINSIC_BIG_INT
    JS_AddIntrinsicBigInt(ctx);
#endif
    JS_AddIntrinsicEval(ctx);

    for (module = qjs_modules; *module != NULL; module++) {
        if ((*module)->init(ctx, (*module)->name) == NULL) {
            goto failed;
        }
    }

    if (addons != NULL) {
        for (module = addons; *module != NULL; module++) {
            if ((*module)->init(ctx, (*module)->name) == NULL) {
                goto failed;
            }
        }
    }

    global_obj = JS_GetGlobalObject(ctx);

    if (qjs_add_intrinsic_njs(ctx, global_obj) < 0) {
        goto failed;
    }

    if (qjs_add_intrinsic_text_decoder(ctx, global_obj) < 0) {
        goto failed;
    }

    if (qjs_add_intrinsic_text_encoder(ctx, global_obj) < 0) {
        goto failed;
    }

    if (qjs_add_intrinsic_btoa_atob(ctx, global_obj) < 0) {
        goto failed;
    }

    prop = JS_NewAtom(ctx, "eval");
    if (prop == JS_ATOM_NULL) {
        goto failed;
    }

    ret = JS_DeleteProperty(ctx, global_obj, prop, 0);
    JS_FreeAtom(ctx, prop);
    if (ret < 0) {
        goto failed;
    }

    prop = JS_NewAtom(ctx, "Function");
    if (prop == JS_ATOM_NULL) {
        goto failed;
    }

    ret = JS_DeleteProperty(ctx, global_obj, prop, 0);
    JS_FreeAtom(ctx, prop);
    if (ret < 0) {
        goto failed;
    }

    JS_FreeValue(ctx, global_obj);

    return ctx;

failed:

    JS_FreeValue(ctx, global_obj);
    JS_FreeContext(ctx);

    return NULL;
}


void *
qjs_chb_ctx_alloc(void *ctx, size_t size)
{
    return js_malloc(ctx, size);
}


void
qjs_chb_ctx_free(void *ctx, void *p)
{
    js_free(ctx, p);
}


void *
qjs_chb_rt_alloc(void *rt, size_t size)
{
    return js_malloc_rt(rt, size);
}


void
qjs_chb_rt_free(void *rt, void *p)
{
    js_free_rt(rt, p);
}


static qjs_njs_t *
qjs_njs(JSContext *ctx)
{
    JSValue    obj;
    qjs_njs_t  *njs;

    obj = JS_GetClassProto(ctx, QJS_CORE_CLASS_ID_NJS_OBJECT);
    njs = JS_GetOpaque(obj, QJS_CORE_CLASS_ID_NJS);
    JS_FreeValue(ctx, obj);

    return njs;
}


JSValue
qjs_call_exit_hook(JSContext *ctx)
{
    JSValue              hook, ret, *slot;
    qjs_njs_t           *njs;
#ifdef NJS_HAVE_QUICKJS_CONTINUATION_DATA
    qjs_continuation_t  *cont;

    cont = qjs_continuation_get(ctx);
    if (cont != NULL) {
        slot = &cont->hooks[QJS_NJS_HOOK_EXIT];
        goto call;
    }
#endif

    njs = qjs_njs(ctx);
    if (njs == NULL) {
        return JS_UNDEFINED;
    }

    slot = &njs->hooks[QJS_NJS_HOOK_EXIT];

#ifdef NJS_HAVE_QUICKJS_CONTINUATION_DATA
call:
#endif

    if (!JS_IsFunction(ctx, *slot)) {
        return JS_UNDEFINED;
    }

    hook = *slot;
    *slot = JS_UNDEFINED;

    ret = JS_Call(ctx, hook, JS_UNDEFINED, 0, NULL);

    JS_FreeValue(ctx, hook);

    if (JS_IsException(ret)) {
        return ret;
    }

    JS_FreeValue(ctx, ret);

    return JS_UNDEFINED;
}


void
qjs_clear_hooks(JSContext *ctx)
{
    unsigned             i;
    JSValue             *hooks;
    qjs_njs_t           *njs;
#ifdef NJS_HAVE_QUICKJS_CONTINUATION_DATA
    qjs_continuation_t  *cont;

    cont = qjs_continuation_get(ctx);
    if (cont != NULL) {
        hooks = cont->hooks;
        goto clear;
    }
#endif

    njs = qjs_njs(ctx);
    if (njs == NULL) {
        return;
    }

    hooks = njs->hooks;

#ifdef NJS_HAVE_QUICKJS_CONTINUATION_DATA
clear:
#endif

    for (i = 0; i < QJS_NJS_HOOK_MAX; i++) {
        JS_FreeValue(ctx, hooks[i]);
        hooks[i] = JS_UNDEFINED;
    }
}


#ifdef NJS_HAVE_QUICKJS_CONTINUATION_DATA

JSValue
qjs_continuation_create(JSContext *ctx, void *data, void *external)
{
    JSValue              obj;
    qjs_continuation_t  *cont;

    obj = JS_NewObjectClass(ctx, QJS_CORE_CLASS_ID_CONTINUATION);
    if (JS_IsException(obj)) {
        return JS_EXCEPTION;
    }

    cont = js_mallocz(ctx, sizeof(qjs_continuation_t));
    if (cont == NULL) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }

    cont->data = data;
    cont->external = external;
    cont->hooks[QJS_NJS_HOOK_EXIT] = JS_UNDEFINED;

    JS_SetOpaque(obj, cont);

    return obj;
}


qjs_continuation_t *
qjs_continuation_get(JSContext *ctx)
{
    JSValue              val;
    qjs_continuation_t  *cont;

    val = JS_GetContinuationData(ctx);
    if (!JS_IsObject(val)) {
        JS_FreeValue(ctx, val);
        return NULL;
    }

    cont = JS_GetOpaque(val, QJS_CORE_CLASS_ID_CONTINUATION);
    JS_FreeValue(ctx, val);

    return cont;
}


void
qjs_continuation_detach(JSContext *ctx, JSValueConst val)
{
    unsigned             i;
    qjs_continuation_t  *cont;

    if (!JS_IsObject(val)) {
        return;
    }

    cont = JS_GetOpaque(val, QJS_CORE_CLASS_ID_CONTINUATION);
    if (cont == NULL) {
        return;
    }

    cont->data = NULL;
    cont->external = NULL;

    for (i = 0; i < njs_nitems(cont->hooks); i++) {
        JS_FreeValue(ctx, cont->hooks[i]);
        cont->hooks[i] = JS_UNDEFINED;
    }
}


static void
qjs_continuation_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    unsigned             i;
    qjs_continuation_t  *cont;

    cont = JS_GetOpaque(val, QJS_CORE_CLASS_ID_CONTINUATION);
    if (cont != NULL) {
        for (i = 0; i < njs_nitems(cont->hooks); i++) {
            JS_MarkValue(rt, cont->hooks[i], mark_func);
        }
    }
}


static void
qjs_continuation_finalizer(JSRuntime *rt, JSValue val)
{
    unsigned             i;
    qjs_continuation_t  *cont;

    cont = JS_GetOpaque(val, QJS_CORE_CLASS_ID_CONTINUATION);
    if (cont != NULL) {
        for (i = 0; i < njs_nitems(cont->hooks); i++) {
            JS_FreeValueRT(rt, cont->hooks[i]);
        }

        js_free_rt(rt, cont);
    }
}

#endif


static int
qjs_add_intrinsic_njs(JSContext *cx, JSValueConst global)
{
    JSValue    obj, proto;
    qjs_njs_t  *njs;

    if (JS_NewClass(JS_GetRuntime(cx), QJS_CORE_CLASS_ID_NJS,
                    &qjs_njs_class) < 0)
    {
        return -1;
    }

    /*
     * The class is used only to keep the njs object in its prototype
     * slot, so the exit hook does not depend on the "njs" global property.
     */

    if (JS_NewClass(JS_GetRuntime(cx), QJS_CORE_CLASS_ID_NJS_OBJECT,
                    &qjs_njs_object_class) < 0)
    {
        return -1;
    }

#ifdef NJS_HAVE_QUICKJS_CONTINUATION_DATA
    if (JS_NewClass(JS_GetRuntime(cx), QJS_CORE_CLASS_ID_CONTINUATION,
                    &qjs_continuation_class) < 0)
    {
        return -1;
    }
#endif

    proto = JS_NewObject(cx);
    if (JS_IsException(proto)) {
        return -1;
    }

    JS_SetPropertyFunctionList(cx, proto, qjs_njs_proto,
                               njs_nitems(qjs_njs_proto));

    JS_SetClassProto(cx, QJS_CORE_CLASS_ID_NJS, proto);

    obj = JS_NewObjectClass(cx, QJS_CORE_CLASS_ID_NJS);
    if (JS_IsException(obj)) {
        return -1;
    }

    njs = js_mallocz(cx, sizeof(qjs_njs_t));
    if (njs == NULL) {
        JS_FreeValue(cx, obj);
        return -1;
    }

    njs->hooks[QJS_NJS_HOOK_EXIT] = JS_UNDEFINED;

    JS_SetOpaque(obj, njs);

    JS_SetClassProto(cx, QJS_CORE_CLASS_ID_NJS_OBJECT, JS_DupValue(cx, obj));

    if (JS_SetPropertyStr(cx, global, "njs", obj) < 0) {
        return -1;
    }

    return 0;
}


static void
qjs_njs_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    unsigned   i;
    qjs_njs_t  *njs;

    njs = JS_GetOpaque(val, QJS_CORE_CLASS_ID_NJS);
    if (njs != NULL) {
        for (i = 0; i < njs_nitems(njs->hooks); i++) {
            JS_MarkValue(rt, njs->hooks[i], mark_func);
        }
    }
}


static void
qjs_njs_finalizer(JSRuntime *rt, JSValue val)
{
    unsigned   i;
    qjs_njs_t  *njs;

    njs = JS_GetOpaque(val, QJS_CORE_CLASS_ID_NJS);
    if (njs != NULL) {
        for (i = 0; i < njs_nitems(njs->hooks); i++) {
            JS_FreeValueRT(rt, njs->hooks[i]);
        }

        js_free_rt(rt, njs);
    }
}


static JSValue
qjs_njs_on(JSContext *ctx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    unsigned             i, n;
    qjs_njs_t           *njs;
    njs_str_t            name;
#ifdef NJS_HAVE_QUICKJS_CONTINUATION_DATA
    qjs_continuation_t  *cont;
#endif

    static const njs_str_t hooks[] = {
        njs_str("exit"),
    };

    njs = JS_GetOpaque2(ctx, this_val, QJS_CORE_CLASS_ID_NJS);
    if (njs == NULL) {
        return JS_EXCEPTION;
    }

    name.start = (u_char *) JS_ToCStringLen(ctx, &name.length, argv[0]);
    if (name.start == NULL) {
        return JS_EXCEPTION;
    }

    i = 0;
    n = njs_nitems(hooks);

    while (i < n) {
        if (njs_strstr_eq(&name, &hooks[i])) {
            break;
        }

        i++;
    }

    if (i == n) {
        JS_ThrowTypeError(ctx, "unknown hook \"%s\"", name.start);
        JS_FreeCString(ctx, (const char *) name.start);
        return JS_EXCEPTION;
    }

    JS_FreeCString(ctx, (const char *) name.start);

    if (!JS_IsFunction(ctx, argv[1]) && !JS_IsNull(argv[1])) {
        JS_ThrowTypeError(ctx, "callback is not a function or null");
        return JS_EXCEPTION;
    }

#ifdef NJS_HAVE_QUICKJS_CONTINUATION_DATA
    cont = qjs_continuation_get(ctx);
    if (cont != NULL) {
        JS_FreeValue(ctx, cont->hooks[i]);
        cont->hooks[i] = JS_DupValue(ctx, argv[1]);
        return JS_UNDEFINED;
    }
#endif

    JS_FreeValue(ctx, njs->hooks[i]);
    njs->hooks[i] = JS_DupValue(ctx, argv[1]);

    return JS_UNDEFINED;
}


static JSValue
qjs_process_env(JSContext *ctx, JSValueConst this_val)
{
    int         ret;
    char        **ep;
    JSValue     obj;
    JSAtom      atom;
    JSValue     str, name;
    const char  *entry, *value;

    obj = JS_NewObject(ctx);
    if (JS_IsException(obj)) {
        return JS_EXCEPTION;
    }

    ep = environ;

    while (*ep != NULL) {
        entry = *ep++;

        value = (const char *) njs_strchr(entry, '=');
        if (value == NULL) {
            continue;
        }

        str = JS_UNDEFINED;
        name = JS_NewStringLen(ctx, entry, value - entry);
        if (JS_IsException(name)) {
            goto error;
        }

        value++;

        str = JS_NewStringLen(ctx, value, njs_strlen(value));
        if (JS_IsException(str)) {
            goto error;
        }

        atom = JS_ValueToAtom(ctx, name);
        if (atom == JS_ATOM_NULL) {
            goto error;
        }

        ret = JS_DefinePropertyValue(ctx, obj, atom, str, JS_PROP_C_W_E);
        JS_FreeAtom(ctx, atom);
        if (ret < 0) {
            str = JS_UNDEFINED;
            goto error;
        }

        JS_FreeValue(ctx, name);
    }

    return obj;

error:

    JS_FreeValue(ctx, name);
    JS_FreeValue(ctx, str);
    JS_FreeValue(ctx, obj);

    return JS_EXCEPTION;
}


static JSValue
qjs_process_kill(JSContext *ctx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    int                 signo, pid;
    JSValue             ret;
    njs_str_t           name;
    const char          *signal;
    qjs_signal_entry_t  *entry;

    if (JS_ToInt32(ctx, &pid, argv[0]) < 0) {
        return JS_EXCEPTION;
    }

    signo = SIGTERM;

    if (JS_IsNumber(argv[1])) {
        if (JS_ToInt32(ctx, &signo, argv[1]) < 0) {
            return JS_EXCEPTION;
        }

        if (signo < 0 || signo >= NSIG) {
            return JS_ThrowTypeError(ctx, "unknown signal: %d", signo);
        }

    } else {
        signal = JS_ToCString(ctx, argv[1]);
        if (signal == NULL) {
            return JS_EXCEPTION;
        }

        if (njs_strlen(signal) < 3 || memcmp(signal, "SIG", 3) != 0) {
            ret = JS_ThrowTypeError(ctx, "unknown signal: %s", signal);
            JS_FreeCString(ctx, signal);
            return ret;
        }

        name.start = (u_char *) signal + 3;
        name.length = njs_strlen(signal) - 3;

        for (entry = qjs_signals_table; entry->name.length != 0; entry++) {
            if (njs_strstr_eq(&entry->name, &name)) {
                signo = entry->value;
                break;
            }
        }

        if (entry->name.length == 0) {
            ret = JS_ThrowTypeError(ctx, "unknown signal: %s", signal);
            JS_FreeCString(ctx, signal);
            return ret;
        }

        JS_FreeCString(ctx, signal);
    }

    if (kill(pid, signo) < 0) {
        return JS_ThrowTypeError(ctx, "kill failed with (%d:%s)", errno,
                                 strerror(errno));
    }

    return JS_TRUE;
}


static JSValue
qjs_process_pid(JSContext *ctx, JSValueConst this_val)
{
    return JS_NewInt32(ctx, getpid());
}


static JSValue
qjs_process_ppid(JSContext *ctx, JSValueConst this_val)
{
    return JS_NewInt32(ctx, getppid());
}


JSValue
qjs_process_object(JSContext *ctx, int argc, const char **argv)
{
    int      i;
    JSValue  obj, str, val;

    val = JS_NewArray(ctx);
    if (JS_IsException(val)) {
        return JS_EXCEPTION;
    }

    for (i = 0; i < argc; i++) {
        str = JS_NewStringLen(ctx, argv[i], njs_strlen(argv[i]));
        if (JS_IsException(str)) {
            JS_FreeValue(ctx, val);
            return JS_EXCEPTION;
        }

        if (JS_DefinePropertyValueUint32(ctx, val, i, str, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, val);
            return JS_EXCEPTION;
        }
    }

    obj = JS_NewObject(ctx);
    if (JS_IsException(obj)) {
        JS_FreeValue(ctx, val);
        return JS_EXCEPTION;
    }

    JS_SetPropertyFunctionList(ctx, obj, qjs_process_proto,
                               njs_nitems(qjs_process_proto));

    if (JS_SetPropertyStr(ctx, obj, "argv", val) < 0) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }

    return obj;
}


static int
qjs_text_decoder_encoding_arg(JSContext *cx, int argc, JSValueConst *argv,
    qjs_text_decoder_t *td)
{
    njs_str_t             str;
    qjs_encoding_label_t  *label;

    if (argc < 1) {
        td->encoding = QJS_ENCODING_UTF8;
        return 0;
    }

    str.start = (u_char *) JS_ToCStringLen(cx, &str.length, argv[0]);
    if (str.start == NULL) {
        JS_ThrowOutOfMemory(cx);
        return -1;
    }

    for (label = &qjs_encoding_labels[0]; label->name.length != 0; label++) {
        if (njs_strstr_eq(&str, &label->name)) {
            td->encoding = label->encoding;
            JS_FreeCString(cx, (char *) str.start);
            return 0;
        }
    }

    JS_ThrowTypeError(cx, "The \"%.*s\" encoding is not supported",
                     (int) str.length, str.start);
    JS_FreeCString(cx, (char *) str.start);

    return -1;
}


static int
qjs_text_decoder_options(JSContext *cx, int argc, JSValueConst *argv,
    qjs_text_decoder_t *td)
{
    JSValue  val;

    if (argc < 2) {
        td->fatal = 0;
        td->ignore_bom = 0;

        return 0;
    }

    val = JS_GetPropertyStr(cx, argv[1], "fatal");
    if (JS_IsException(val)) {
        return -1;
    }

    td->fatal = JS_ToBool(cx, val);
    JS_FreeValue(cx, val);

    val = JS_GetPropertyStr(cx, argv[1], "ignoreBOM");
    if (JS_IsException(val)) {
        return -1;
    }

    td->ignore_bom = JS_ToBool(cx, val);
    JS_FreeValue(cx, val);

    return 0;
}


static JSValue
qjs_text_decoder_ctor(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    JSValue             obj;
    qjs_text_decoder_t  *td;

    obj = JS_NewObjectClass(cx, QJS_CORE_CLASS_ID_TEXT_DECODER);
    if (JS_IsException(obj)) {
        return JS_EXCEPTION;
    }

    td = js_mallocz(cx, sizeof(qjs_text_decoder_t));
    if (td == NULL) {
        JS_ThrowOutOfMemory(cx);
        JS_FreeValue(cx, obj);
        return JS_EXCEPTION;
    }

    if (qjs_text_decoder_encoding_arg(cx, argc, argv, td) < 0) {
        js_free(cx, td);
        JS_FreeValue(cx, obj);
        return JS_EXCEPTION;
    }

    if (qjs_text_decoder_options(cx, argc, argv, td) < 0) {
        js_free(cx, td);
        JS_FreeValue(cx, obj);
        return JS_EXCEPTION;
    }

    njs_utf8_decode_init(&td->ctx);

    JS_SetOpaque(obj, td);

    return obj;
}


static int
qjs_add_intrinsic_text_decoder(JSContext *cx, JSValueConst global)
{
    JSValue  ctor, proto;

    if (JS_NewClass(JS_GetRuntime(cx), QJS_CORE_CLASS_ID_TEXT_DECODER,
                    &qjs_text_decoder_class) < 0)
    {
        return -1;
    }

    proto = JS_NewObject(cx);
    if (JS_IsException(proto)) {
        return -1;
    }

    JS_SetPropertyFunctionList(cx, proto, qjs_text_decoder_proto,
                               njs_nitems(qjs_text_decoder_proto));

    JS_SetClassProto(cx, QJS_CORE_CLASS_ID_TEXT_DECODER, proto);

    ctor = JS_NewCFunction2(cx, qjs_text_decoder_ctor, "TextDecoder", 2,
                              JS_CFUNC_constructor, 0);
    if (JS_IsException(ctor)) {
        return -1;
    }

    JS_SetConstructor(cx, ctor, proto);

    return JS_SetPropertyStr(cx, global, "TextDecoder", ctor);
}


static JSValue
qjs_text_decoder_decode(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    int                   stream, bom_seen;
    size_t                size;
    u_char                *dst;
    JSValue               ret;
    ssize_t               length;
    njs_str_t             data;
    const u_char          *end;
    qjs_text_decoder_t    *td;
    njs_unicode_decode_t  ctx, next;

    td = JS_GetOpaque(this_val, QJS_CORE_CLASS_ID_TEXT_DECODER);
    if (td == NULL) {
        return JS_ThrowTypeError(cx, "'this' is not a TextDecoder");
    }

    stream = 0;

    if (argc > 1 && !JS_IsNullOrUndefined(argv[1])) {
        ret = JS_GetPropertyStr(cx, argv[1], "stream");
        if (JS_IsException(ret)) {
            return JS_EXCEPTION;
        }

        stream = JS_ToBool(cx, ret);
        JS_FreeValue(cx, ret);
    }

    data.start = NULL;
    data.length = 0;

    if (!JS_IsUndefined(argv[0])) {
        ret = qjs_typed_array_data(cx, argv[0], &data);
        if (JS_IsException(ret)) {
            return ret;
        }
    }

    end = data.start + data.length;

    if (!td->stream) {
        njs_utf8_decode_init(&td->ctx);
        td->bom_seen = 0;
    }

    td->stream = stream;
    ctx = td->ctx;
    bom_seen = td->bom_seen;

    if (!td->ignore_bom && !bom_seen) {
        bom_seen = njs_utf8_bom(&ctx, (const u_char **) &data.start, end);
    }

    next = ctx;

    length = njs_utf8_stream_length(&next, data.start, end - data.start,
                                    !stream, td->fatal, &size);

    if (length == -1) {
        td->ctx = next;
        return JS_ThrowTypeError(cx, "The encoded data was not valid");
    }

    dst = js_malloc(cx, size + 1);
    if (dst == NULL) {
        JS_ThrowOutOfMemory(cx);
        return JS_EXCEPTION;
    }

    (void) njs_utf8_stream_encode(&ctx, data.start, end, dst, !stream, 0);

    ret = JS_NewStringLen(cx, (const char *) dst, size);
    js_free(cx, dst);

    if (JS_IsException(ret)) {
        return ret;
    }

    td->ctx = ctx;
    td->bom_seen = bom_seen;

    return ret;
}


static JSValue
qjs_text_decoder_encoding(JSContext *ctx, JSValueConst this_val)
{
    qjs_text_decoder_t  *td;

    td = JS_GetOpaque(this_val, QJS_CORE_CLASS_ID_TEXT_DECODER);
    if (td == NULL) {
        return JS_ThrowTypeError(ctx, "'this' is not a TextDecoder");
    }

    switch (td->encoding) {
    case QJS_ENCODING_UTF8:
        return JS_NewString(ctx, "utf-8");
    }

    return JS_UNDEFINED;
}


static JSValue
qjs_text_decoder_fatal(JSContext *ctx, JSValueConst this_val)
{
    qjs_text_decoder_t  *td;

    td = JS_GetOpaque(this_val, QJS_CORE_CLASS_ID_TEXT_DECODER);
    if (td == NULL) {
        return JS_ThrowTypeError(ctx, "'this' is not a TextDecoder");
    }

    return JS_NewBool(ctx, td->fatal);
}


static JSValue
qjs_text_decoder_ignore_bom(JSContext *ctx, JSValueConst this_val)
{
    qjs_text_decoder_t  *td;

    td = JS_GetOpaque(this_val, QJS_CORE_CLASS_ID_TEXT_DECODER);
    if (td == NULL) {
        return JS_ThrowTypeError(ctx, "'this' is not a TextDecoder");
    }

    return JS_NewBool(ctx, td->ignore_bom);
}


static void
qjs_text_decoder_finalizer(JSRuntime *rt, JSValue val)
{
    qjs_text_decoder_t  *td;

    td = JS_GetOpaque(val, QJS_CORE_CLASS_ID_TEXT_DECODER);
    if (td != NULL) {
        js_free_rt(rt, td);
    }
}


static JSValue
qjs_text_encoder_ctor(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    JSValue  obj;

    obj = JS_NewObjectClass(cx, QJS_CORE_CLASS_ID_TEXT_ENCODER);
    if (JS_IsException(obj)) {
        return JS_EXCEPTION;
    }

    JS_SetOpaque(obj, (void *) 1);

    return obj;
}


static int
qjs_add_intrinsic_text_encoder(JSContext *cx, JSValueConst global)
{
    JSValue  ctor, proto;

    proto = JS_NewObject(cx);
    if (JS_IsException(proto)) {
        return -1;
    }

    JS_SetPropertyFunctionList(cx, proto, qjs_text_encoder_proto,
                               njs_nitems(qjs_text_encoder_proto));

    JS_SetClassProto(cx, QJS_CORE_CLASS_ID_TEXT_ENCODER, proto);

    ctor = JS_NewCFunction2(cx, qjs_text_encoder_ctor, "TextEncoder", 0,
                              JS_CFUNC_constructor, 0);
    if (JS_IsException(ctor)) {
        return -1;
    }

    JS_SetConstructor(cx, ctor, proto);

    return JS_SetPropertyStr(cx, global, "TextEncoder", ctor);
}


static JSValue
qjs_text_encoder_encoding(JSContext *ctx, JSValueConst this_val)
{
    return JS_NewString(ctx, "utf-8");
}


static JSValue
qjs_text_encoder_encode(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    void      *te;
    JSValue    len, ta, ret;
    njs_str_t  utf8, dst;

    te = JS_GetOpaque(this_val, QJS_CORE_CLASS_ID_TEXT_ENCODER);
    if (te == NULL) {
        return JS_ThrowTypeError(cx, "'this' is not a TextEncoder");
    }

    if (!JS_IsString(argv[0])) {
        return JS_ThrowTypeError(cx, "The input argument must be a string");
    }

    utf8.start = (u_char *) JS_ToCStringLen(cx, &utf8.length, argv[0]);
    if (utf8.start == NULL) {
        return JS_EXCEPTION;
    }

    len = JS_NewInt64(cx, utf8.length);

    ta = qjs_new_uint8_array(cx, 1, &len);
    if (JS_IsException(ta)) {
        JS_FreeCString(cx, (char *) utf8.start);
        return ta;
    }

    ret = qjs_typed_array_data(cx, ta, &dst);
    if (JS_IsException(ret)) {
        JS_FreeCString(cx, (char *) utf8.start);
        return ret;
    }

    memcpy(dst.start, utf8.start, utf8.length);
    JS_FreeCString(cx, (char *) utf8.start);

    return ta;
}


static int
qjs_is_uint8_array(JSContext *cx, JSValueConst value)
{
    int      ret;
    JSValue  ctor, global;

    global = JS_GetGlobalObject(cx);

    ctor = JS_GetPropertyStr(cx, global, "Uint8Array");
    if (JS_IsException(ctor)) {
        JS_FreeValue(cx, global);
        return -1;
    }

    ret = JS_IsInstanceOf(cx, value, ctor);
    JS_FreeValue(cx, ctor);
    JS_FreeValue(cx, global);

    return ret;
}


static JSValue
qjs_text_encoder_encode_into(JSContext *cx, JSValueConst this_val, int argc,
    JSValueConst *argv)
{
    int                   rc, read, written;
    void                  *te;
    size_t                size;
    u_char                *to, *to_end;
    JSValue               ret;
    uint32_t              cp;
    njs_str_t             utf8, dst;
    const u_char          *start, *end;
    njs_unicode_decode_t  ctx;

    te = JS_GetOpaque(this_val, QJS_CORE_CLASS_ID_TEXT_ENCODER);
    if (te == NULL) {
        return JS_ThrowTypeError(cx, "'this' is not a TextEncoder");
    }

    if (!JS_IsString(argv[0])) {
        return JS_ThrowTypeError(cx, "The input argument must be a string");
    }

    rc = qjs_is_uint8_array(cx, argv[1]);
    if (rc <= 0) {
        if (rc == 0) {
            return JS_ThrowTypeError(cx, "The output argument must be a"
                                     " Uint8Array");
        }

        return JS_EXCEPTION;
    }

    ret = qjs_typed_array_data(cx, argv[1], &dst);
    if (JS_IsException(ret)) {
        return ret;
    }

    utf8.start = (u_char *) JS_ToCStringLen(cx, &utf8.length, argv[0]);
    if (utf8.start == NULL) {
        return JS_EXCEPTION;
    }

    read = 0;
    written = 0;

    start = utf8.start;
    end = start + utf8.length;

    to = dst.start;
    to_end = to + dst.length;

    njs_utf8_decode_init(&ctx);

    while (start < end) {
        cp = njs_utf8_decode(&ctx, &start, end);

        if (cp > NJS_UNICODE_MAX_CODEPOINT) {
            cp = NJS_UNICODE_REPLACEMENT;
        }

        size = njs_utf8_size(cp);

        if (to + size > to_end) {
            break;
        }

        read += (cp > 0xFFFF) ? 2 : 1;
        written += size;

        to = njs_utf8_encode(to, cp);
    }

    JS_FreeCString(cx, (char *) utf8.start);

    ret = JS_NewObject(cx);
    if (JS_IsException(ret)) {
        return ret;
    }

    if (JS_DefinePropertyValueStr(cx, ret, "read", JS_NewInt32(cx, read),
                                  JS_PROP_C_W_E) < 0)
    {
        JS_FreeValue(cx, ret);
        return JS_EXCEPTION;
    }

    if (JS_DefinePropertyValueStr(cx, ret, "written", JS_NewInt32(cx, written),
                                  JS_PROP_C_W_E) < 0)
    {
        JS_FreeValue(cx, ret);
        return JS_EXCEPTION;
    }

    return ret;
}


JSValue
qjs_typed_array_data(JSContext *ctx, JSValueConst value, njs_str_t *data)
{
    size_t   byte_offset, byte_length, bytes_per_element;
    JSValue  ab;

    /* GCC complains about uninitialized variables. */

    byte_offset = 0;
    byte_length = 0;
    bytes_per_element = 1;

    /* TODO: DataView. */

    ab = JS_GetTypedArrayBuffer(ctx, value, &byte_offset, &byte_length,
                                &bytes_per_element);
    if (JS_IsException(ab)) {
        data->start = JS_GetArrayBuffer(ctx, &data->length, value);
        if (data->start == NULL) {
            return JS_EXCEPTION;
        }

        JS_FreeValue(ctx, JS_GetException(ctx));

        return JS_UNDEFINED;
    }

    data->start = JS_GetArrayBuffer(ctx, &data->length, ab);

    JS_FreeValue(ctx, ab);

    if (data->start == NULL) {
        return JS_EXCEPTION;
    }

    if (byte_length > data->length - byte_offset) {
        byte_length = (data->length - byte_offset) & ~(bytes_per_element - 1);
    }

    data->start += byte_offset;
    data->length = byte_length;

    return JS_UNDEFINED;
}


#ifdef NJS_HAVE_QUICKJS_ARRAY_BUFFER_MAX_LEN

#define qjs_array_buffer_create(cx, src, len, free, shared)                    \
    JS_NewArrayBuffer(cx, src, len, 0, free, NULL, shared)


/*
 * ArrayBuffer.prototype.transfer() reallocates the data even when the
 * buffer is not resizable, so the whole realloc contract has to be
 * implemented here.
 */

static void *
qjs_array_buffer_free(JSRuntime *rt, void *opaque, void *ptr, size_t size)
{
    if (size == 0) {
        js_free_rt(rt, ptr);
        return NULL;
    }

    return js_realloc_rt(rt, ptr, size);
}

#else

#define qjs_array_buffer_create(cx, src, len, free, shared)                    \
    JS_NewArrayBuffer(cx, src, len, free, NULL, shared)


static void
qjs_array_buffer_free(JSRuntime *rt, void *opaque, void *ptr)
{
    js_free_rt(rt, ptr);
}

#endif


/*
 * The allocation must use the runtime allocator.  Ownership is transferred
 * on success; the caller retains it on failure.
 */

JSValue
qjs_array_buffer_adopt(JSContext *cx, uint8_t *src, size_t len)
{
    return qjs_array_buffer_create(cx, src, len, qjs_array_buffer_free, 0);
}


/*
 * Library and host failures are reported as Error, since QuickJS-NG makes
 * InternalError uncatchable by JavaScript code.
 */

JSValue
qjs_throw_error(JSContext *cx, const char *fmt, ...)
{
    char     buf[256];
    JSValue  error, message;
    va_list  args;

    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    error = qjs_new_error(cx);
    if (JS_IsException(error)) {
        return JS_EXCEPTION;
    }

    message = JS_NewString(cx, buf);
    if (JS_IsException(message)) {
        JS_FreeValue(cx, error);
        return JS_EXCEPTION;
    }

    if (JS_DefinePropertyValueStr(cx, error, "message", message,
                                  JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE)
        < 0)
    {
        JS_FreeValue(cx, error);
        return JS_EXCEPTION;
    }

    return JS_Throw(cx, error);
}


JSValue
qjs_string_create_chb(JSContext *cx, njs_chb_t *chain)
{
    JSValue    val;
    njs_int_t  ret;
    njs_str_t  str;

    ret = njs_chb_join(chain, &str);

    if (ret != NJS_OK) {
        if (chain->error == NJS_CHB_ERR_OVERFLOW) {
            val = JS_ThrowRangeError(cx, "invalid string length");

        } else {
            val = qjs_throw_error(cx, "failed to create string");
        }

        njs_chb_destroy(chain);

        return val;
    }

    njs_chb_destroy(chain);

    val = JS_NewStringLen(cx, (const char *) str.start, str.length);

    chain->free(chain->pool, str.start);

    return val;
}


void
qjs_free_prop_enum(JSContext *ctx, JSPropertyEnum *tab, uint32_t len)
{
    uint32_t  i;

    for(i = 0; i < len; i++) {
        JS_FreeAtom(ctx, tab[i].atom);
    }

    js_free(ctx, tab);
}


JSValue
qjs_string_hex(JSContext *cx, const njs_str_t *src)
{
    JSValue    ret;
    njs_str_t  dst;
    u_char     buf[1024];

    if (src->length == 0) {
        return JS_NewStringLen(cx, "", 0);
    }

    dst.start = buf;
    dst.length = qjs_hex_encode_length(cx, src);

    if (dst.length <= sizeof(buf)) {
        qjs_hex_encode(cx, src, &dst);
        ret = JS_NewStringLen(cx, (const char *) dst.start, dst.length);

    } else {
        dst.start = js_malloc(cx, dst.length);
        if (dst.start == NULL) {
            return JS_ThrowOutOfMemory(cx);
        }

        qjs_hex_encode(cx, src, &dst);
        ret = JS_NewStringLen(cx, (const char *) dst.start, dst.length);
        js_free(cx, dst.start);
    }

    return ret;
}


JSValue
qjs_string_base64(JSContext *cx, const njs_str_t *src)
{
    JSValue    ret;
    njs_str_t  dst;
    u_char     buf[1024];

    if (src->length == 0) {
        return JS_NewStringLen(cx, "", 0);
    }

    dst.start = buf;
    dst.length = qjs_base64_encode_length(cx, src);

    if (dst.length <= sizeof(buf)) {
        qjs_base64_encode(cx, src, &dst);
        ret = JS_NewStringLen(cx, (const char *) dst.start, dst.length);

    } else {
        dst.start = js_malloc(cx, dst.length);
        if (dst.start == NULL) {
            return JS_ThrowOutOfMemory(cx);
        }

        qjs_base64_encode(cx, src, &dst);
        ret = JS_NewStringLen(cx, (const char *) dst.start, dst.length);
        js_free(cx, dst.start);
    }

    return ret;
}


JSValue
qjs_string_base64url(JSContext *cx, const njs_str_t *src)
{
    size_t     padding;
    JSValue    ret;
    njs_str_t  dst;
    u_char     buf[1024];

    if (src->length == 0) {
        return JS_NewStringLen(cx, "", 0);
    }

    padding = src->length % 3;
    padding = (4 >> padding) & 0x03;

    dst.start = buf;
    dst.length = qjs_base64_encode_length(cx, src) - padding;

    if (dst.length <= sizeof(buf)) {
        qjs_base64url_encode(cx, src, &dst);
        ret = JS_NewStringLen(cx, (const char *) dst.start, dst.length);

    } else {
        dst.start = js_malloc(cx, dst.length);
        if (dst.start == NULL) {
            return JS_ThrowOutOfMemory(cx);
        }

        qjs_base64url_encode(cx, src, &dst);
        ret = JS_NewStringLen(cx, (const char *) dst.start, dst.length);
        js_free(cx, dst.start);
    }

    return ret;
}


int
qjs_array_length(JSContext *cx, JSValueConst arr, uint32_t *plen)
{
    int       ret;
    JSValue   value;
    uint32_t  len;

    value = JS_GetPropertyStr(cx, arr, "length");
    if (JS_IsException(value)) {
        return -1;
    }

    ret = JS_ToUint32(cx, &len, value);
    JS_FreeValue(cx, value);

    if (ret) {
        return -1;
    }

    *plen = len;

    return 0;
}


static JSValue
qjs_promise_fill_trampoline(JSContext *cx, int argc, JSValueConst *argv)
{
    return JS_Call(cx, argv[0], JS_UNDEFINED, 1, &argv[1]);
}


JSValue
qjs_promise_result(JSContext *cx, JSValue result)
{
    JS_BOOL  is_error;
    JSValue  promise, callbacks[2], arguments[2];

    promise = JS_NewPromiseCapability(cx, callbacks);
    if (JS_IsException(promise)) {
        JS_FreeValue(cx, result);
        return JS_EXCEPTION;
    }

    is_error = JS_IsException(result);

    JS_FreeValue(cx, callbacks[!is_error]);
    arguments[0] = callbacks[is_error];
    arguments[1] = is_error ? JS_GetException(cx) : result;

    if (JS_EnqueueJob(cx, qjs_promise_fill_trampoline, 2, arguments) < 0) {
        JS_FreeValue(cx, promise);
        JS_FreeValue(cx, arguments[0]);
        JS_FreeValue(cx, arguments[1]);
        return JS_EXCEPTION;
    }

    JS_FreeValue(cx, arguments[0]);
    JS_FreeValue(cx, arguments[1]);

    return promise;
}
