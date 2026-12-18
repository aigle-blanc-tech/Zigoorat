/*
 * Zigoorat code generator — AST → C source
 *
 * Design patterns:
 *  - Visitor:  cg_gen_expr / cg_gen_stmt dispatch on node kind
 *  - Builder:  Buf accumulates the output C source
 *  - Strategy: cg_type_name / infer_type choose the C representation
 *
 * The output is a self-contained C file: the Zigoorat runtime is embedded
 * in the header, so `gcc generated.c -lm` produces a native binary.
 */

#include "codegen.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>

/* ── Embedded runtime (emitted into every generated file) ────────── */

static const char* CG_HEADER =
"#include <stdio.h>\n"
"#include <stdlib.h>\n"
"#include <string.h>\n"
"#include <stdbool.h>\n"
"#include <stdint.h>\n"
"#include <stdarg.h>\n"
"#include <setjmp.h>\n"
"#include <math.h>\n"
"\n"
"/* ── Zigoorat Runtime ───────────────────────────────────────────── */\n"
"/* error handling: handler stack + throw */\n"
"static jmp_buf zg_handlers[64];\n"
"static int    zg_hdepth  = 0;\n"
"static char   zg_errmsg[512];\n"
"\n"
"static void zg_throw(const char* msg) {\n"
"    snprintf(zg_errmsg, sizeof(zg_errmsg), \"%s\", msg ? msg : \"error\");\n"
"    if (zg_hdepth <= 0) {\n"
"        fprintf(stderr, \"Zigoorat error: %s\\n\", zg_errmsg);\n"
"        exit(1);\n"
"    }\n"
"    zg_hdepth--;\n"
"    longjmp(zg_handlers[zg_hdepth], 1);\n"
"}\n"
"/* rethrow the current error (used by zfinally propagation) */\n"
"static void zg_rethrow(void) {\n"
"    if (zg_hdepth <= 0) {\n"
"        fprintf(stderr, \"Zigoorat error: %s\\n\", zg_errmsg);\n"
"        exit(1);\n"
"    }\n"
"    zg_hdepth--;\n"
"    longjmp(zg_handlers[zg_hdepth], 1);\n"
"}\n"
"static int64_t zg_idiv(int64_t a, int64_t b) {\n"
"    if (b == 0) zg_throw(\"division by zero\");\n"
"    return a / b;\n"
"}\n"
"static int64_t zg_imod(int64_t a, int64_t b) {\n"
"    if (b == 0) zg_throw(\"division by zero\");\n"
"    return a % b;\n"
"}\n"
"typedef struct { int64_t* data; int64_t len, cap; } ZgIntArr;\n"
"typedef struct { double* data; int64_t len, cap; } ZgFloatArr;\n"
"typedef struct { void** data; int64_t* tags; int64_t len, cap; } ZgList;\n"
"typedef struct { char** keys; void** vals; int64_t len, cap; } ZgDict;\n"
"typedef struct { int64_t** rows; int64_t len, cap, row_cap, cols_len; } ZgIntArr2D;\n"
"/* any-value: tags -1=null 0=int 1=float 2=string 3=bool 4=list 5=arr 6=dict */\n"
"typedef struct { int64_t tag; void* val; } ZgAny;\n"
"\n"
"static ZgIntArr zg_int_arr_new(int64_t cap) {\n"
"    ZgIntArr a = {0}; if (cap < 4) cap = 4; a.cap = cap;\n"
"    a.data = (int64_t*)calloc((size_t)cap, sizeof(int64_t)); return a;\n"
"}\n"
"static void zg_int_arr_push(ZgIntArr* a, int64_t v) {\n"
"    if (a->len >= a->cap) { a->cap *= 2; a->data = (int64_t*)realloc(a->data, (size_t)a->cap * sizeof(int64_t)); }\n"
"    a->data[a->len++] = v;\n"
"}\n"
"static void zg_iset(ZgIntArr* a, int64_t i, int64_t v) {\n"
"    if (i < 0) return;\n"
"    if (i >= a->cap) { int64_t nc = a->cap > 0 ? a->cap : 4; while (nc <= i) nc *= 2;\n"
"        a->data = (int64_t*)realloc(a->data, (size_t)nc * sizeof(int64_t));\n"
"        memset(a->data + a->cap, 0, (size_t)(nc - a->cap) * sizeof(int64_t)); a->cap = nc; }\n"
"    if (i >= a->len) a->len = i + 1;\n"
"    a->data[i] = v;\n"
"}\n"
"static ZgList zg_list_new(void) {\n"
"    ZgList l = {0}; l.cap = 8; l.data = (void**)calloc(8, sizeof(void*));\n"
"    l.tags = (int64_t*)calloc(8, sizeof(int64_t)); return l;\n"
"}\n"
"static void zg_list_push(ZgList* l, void* val, int64_t tag) {\n"
"    if (l->len >= l->cap) { l->cap *= 2;\n"
"        l->data = (void**)realloc(l->data, (size_t)l->cap * sizeof(void*));\n"
"        l->tags = (int64_t*)realloc(l->tags, (size_t)l->cap * sizeof(int64_t)); }\n"
"    l->data[l->len] = val; l->tags[l->len] = tag; l->len++;\n"
"}\n"
"static void zg_list_append(ZgList* l, void* val, int64_t tag) { zg_list_push(l, val, tag); }\n"
"/* forward declarations (renderers are mutually recursive) */\n"
"static char* zg_list_to_str(const ZgList* l);\n"
"static char* zg_any_to_str(const ZgAny* v);\n"
"static ZgDict zg_dict_new(void) {\n"
"    ZgDict d = {0}; d.cap = 16;\n"
"    d.keys = (char**)calloc(16, sizeof(char*)); d.vals = (void**)calloc(16, sizeof(void*));\n"
"    return d;\n"
"}\n"
"static void zg_dict_set(ZgDict* d, char* key, void* val) {\n"
"    for (int64_t i = 0; i < d->len; i++)\n"
"        if (strcmp(d->keys[i], key) == 0) { d->vals[i] = val; return; }\n"
"    if (d->len >= d->cap) { d->cap *= 2;\n"
"        d->keys = (char**)realloc(d->keys, (size_t)d->cap * sizeof(char*));\n"
"        d->vals = (void**)realloc(d->vals, (size_t)d->cap * sizeof(void*)); }\n"
"    d->keys[d->len] = key; d->vals[d->len] = val; d->len++;\n"
"}\n"
"static void* zg_dict_get(ZgDict* d, char* key) {\n"
"    for (int64_t i = 0; i < d->len; i++)\n"
"        if (strcmp(d->keys[i], key) == 0) return d->vals[i];\n"
"    return NULL;\n"
"}\n"
"/* tagged dict read: values are stored as ZgAny* (missing → null any) */\n"
"static ZgAny zg_dict_get_any(const ZgDict* d, const char* key) {\n"
"    ZgAny miss; miss.tag = -1; miss.val = 0;\n"
"    if (!d) return miss;\n"
"    for (int64_t i = 0; i < d->len; i++)\n"
"        if (strcmp(d->keys[i], key) == 0) {\n"
"            ZgAny* p = (ZgAny*)d->vals[i];\n"
"            return p ? *p : miss;\n"
"        }\n"
"    return miss;\n"
"}\n"
"static ZgIntArr2D zg_i2d_new(int64_t row_cap) {\n"
"    ZgIntArr2D m = {0}; if (row_cap < 4) row_cap = 4; m.cap = row_cap; m.row_cap = row_cap;\n"
"    m.rows = (int64_t**)calloc((size_t)row_cap, sizeof(int64_t*)); return m;\n"
"}\n"
"static int64_t* zg_i2d_row(ZgIntArr2D* m, int64_t i) {\n"
"    if (i >= m->cap) { int64_t nc = m->cap > 0 ? m->cap : 4; while (nc <= i) nc *= 2;\n"
"        m->rows = (int64_t**)realloc(m->rows, (size_t)nc * sizeof(int64_t*));\n"
"        memset(m->rows + m->cap, 0, (size_t)(nc - m->cap) * sizeof(int64_t*)); m->cap = nc; }\n"
"    if (!m->rows[i]) m->rows[i] = (int64_t*)calloc((size_t)m->row_cap, sizeof(int64_t));\n"
"    if (i >= m->len) m->len = i + 1;\n"
"    return m->rows[i];\n"
"}\n"
"static void zg_i2d_set(ZgIntArr2D* m, int64_t i, int64_t j, int64_t v) {\n"
"    if (i < 0 || j < 0) return;\n"
"    int64_t* row = zg_i2d_row(m, i);\n"
"    if (j >= m->row_cap) { int64_t nc = m->row_cap; while (nc <= j) nc *= 2;\n"
"        for (int64_t r = 0; r < m->len; r++)\n"
"            m->rows[r] = (int64_t*)realloc(m->rows[r], (size_t)nc * sizeof(int64_t));\n"
"        m->row_cap = nc; row = zg_i2d_row(m, i); }\n"
"    row[j] = v;\n"
"    if (j + 1 > m->cols_len) m->cols_len = j + 1;\n"
"}\n"
"static int64_t zg_i2d_get(ZgIntArr2D* m, int64_t i, int64_t j) {\n"
"    if (i < 0 || i >= m->len || !m->rows[i]) return 0;\n"
"    if (j < 0 || j >= m->row_cap) return 0;\n"
"    return m->rows[i][j];\n"
"}\n"
"static int64_t zg_i2d_cols(ZgIntArr2D* m) { return m->cols_len; }\n"
"static char* zg_int_to_str(int64_t v) {\n"
"    char buf[32]; snprintf(buf, sizeof(buf), \"%lld\", (long long)v);\n"
"    char* r = (char*)malloc(strlen(buf) + 1); strcpy(r, buf); return r;\n"
"}\n"
"static char* zg_float_to_str(double v) {\n"
"    char buf[64]; snprintf(buf, sizeof(buf), \"%g\", v);\n"
"    char* r = (char*)malloc(strlen(buf) + 1); strcpy(r, buf); return r;\n"
"}\n"
"static char* zg_char_at(const char* s, int64_t i) {\n"
"    size_t n = s ? strlen(s) : 0;\n"
"    char* r = (char*)malloc(2);\n"
"    if (s && i >= 0 && (size_t)i < n) { r[0] = s[i]; }\n"
"    else { r[0] = '\\0'; }\n"
"    r[1] = '\\0';\n"
"    return r;\n"
"}\n"
"static char* zg_str_slice(const char* s, int64_t a, int64_t b) {\n"
"    size_t n = s ? strlen(s) : 0;\n"
"    if (a < 0) a = 0;\n"
"    if (b > (int64_t)n) b = (int64_t)n;\n"
"    if (a >= b) { char* r = (char*)malloc(1); r[0] = '\\0'; return r; }\n"
"    size_t len = (size_t)(b - a);\n"
"    char* r = (char*)malloc(len + 1);\n"
"    memcpy(r, s + a, len); r[len] = '\\0';\n"
"    return r;\n"
"}\n"
"static ZgIntArr zg_iarr_slice(const ZgIntArr* a, int64_t lo, int64_t hi) {\n"
"    ZgIntArr r = {0};\n"
"    if (lo < 0) lo = 0;\n"
"    if (hi > a->len) hi = a->len;\n"
"    if (lo >= hi) return r;\n"
"    r.len = hi - lo; r.cap = r.len;\n"
"    r.data = (int64_t*)malloc((size_t)r.len * sizeof(int64_t));\n"
"    memcpy(r.data, a->data + lo, (size_t)r.len * sizeof(int64_t));\n"
"    return r;\n"
"}\n"
"static char* zg_concat(const char* a, const char* b) {\n"
"    size_t la = strlen(a), lb = strlen(b);\n"
"    char* r = (char*)malloc(la + lb + 1);\n"
"    memcpy(r, a, la); memcpy(r + la, b, lb + 1); return r;\n"
"}\n"
"/* list slot → ZgAny (tags match: 0 int,1 float,2 str,3 bool,4 list,5 arr,6 dict) */\n"
"static ZgAny zg_list_get(const ZgList* l, int64_t i) {\n"
"    ZgAny a;\n"
"    if (!l || i < 0 || i >= l->len) { a.tag = -1; a.val = 0; return a; }\n"
"    a.tag = l->tags[i];\n"
"    a.val = l->data[i];\n"
"    return a;\n"
"}\n"
"static char* zg_iarr_to_str(const ZgIntArr* a) {\n"
"    size_t cap = 64, len = 0; char* buf = (char*)malloc(cap);\n"
"    len += (size_t)snprintf(buf, cap, \"[\");\n"
"    for (int64_t i = 0; i < a->len; i++) {\n"
"        while (len + 32 >= cap) { cap *= 2; buf = (char*)realloc(buf, cap); }\n"
"        len += (size_t)snprintf(buf + len, cap - len, \"%s%lld\",\n"
"                                i ? \", \" : \"\", (long long)a->data[i]); }\n"
"    while (len + 2 >= cap) { cap *= 2; buf = (char*)realloc(buf, cap); }\n"
"    snprintf(buf + len, cap - len, \"]\");\n"
"    return buf;\n"
"}\n"
"/* dict → \"{key: value, ...}\" (values are tagged ZgAny*) */\n"
"static char* zg_dict_to_str(const ZgDict* d) {\n"
"    size_t cap = 128, len = 0; char* buf = (char*)malloc(cap);\n"
"    if (!d) { buf[0] = '{'; buf[1] = '}'; buf[2] = '\\0'; return buf; }\n"
"    buf[len++] = '{';\n"
"    for (int64_t i = 0; i < d->len; i++) {\n"
"        ZgAny* v = (ZgAny*)d->vals[i];\n"
"        char* vs = v ? zg_any_to_str(v) : (char*)\"null\";\n"
"        while (len + strlen(d->keys[i]) + strlen(vs) + 8 >= cap) {\n"
"            cap *= 2; buf = (char*)realloc(buf, cap); }\n"
"        len += (size_t)snprintf(buf + len, cap - len, \"%s%s: %s\",\n"
"                                i ? \", \" : \"\", d->keys[i], vs); }\n"
"    while (len + 2 >= cap) { cap *= 2; buf = (char*)realloc(buf, cap); }\n"
"    buf[len++] = '}'; buf[len] = '\\0';\n"
"    return buf;\n"
"}\n"
"/* list → \"[e1, e2, ...]\" — nested lists/arrays/dicts render recursively\n"
"   (tags: 0 int, 1 float, 2 string, 3 bool, 4 list, 5 int[], 6 dict) */\n"
"static char* zg_list_to_str(const ZgList* l) {\n"
"    size_t cap = 256, len = 0; char* buf = (char*)malloc(cap);\n"
"    len += (size_t)snprintf(buf, cap, \"[\");\n"
"    for (int64_t i = 0; i < l->len; i++) {\n"
"        char* tmp;\n"
"        switch (l->tags[i]) {\n"
"            case 0: tmp = zg_int_to_str((int64_t)(intptr_t)l->data[i]); break;\n"
"            case 1: tmp = zg_float_to_str(l->data[i] ? *(double*)l->data[i] : 0.0); break;\n"
"            case 2: tmp = (char*)(l->data[i] ? l->data[i] : (void*)\"\"); break;\n"
"            case 3: tmp = (intptr_t)l->data[i] ? (char*)\"true\" : (char*)\"false\"; break;\n"
"            case 4: tmp = zg_list_to_str((ZgList*)l->data[i]); break;\n"
"            case 5: tmp = zg_iarr_to_str((ZgIntArr*)l->data[i]); break;\n"
"            case 6: tmp = zg_dict_to_str((ZgDict*)l->data[i]); break;\n"
"            default: tmp = (char*)\"null\"; break; }\n"
"        while (len + strlen(tmp) + 4 >= cap) { cap *= 2; buf = (char*)realloc(buf, cap); }\n"
"        if (i > 0) len += (size_t)snprintf(buf + len, cap - len, \", \");\n"
"        len += (size_t)snprintf(buf + len, cap - len, \"%s\", tmp); }\n"
"    while (len + 2 >= cap) { cap *= 2; buf = (char*)realloc(buf, cap); }\n"
"    snprintf(buf + len, cap - len, \"]\");\n"
"    return buf;\n"
"}\n"
"/* ── any-value helpers ── */\n"
"static ZgAny zg_any_null(void) { ZgAny a; a.tag = -1; a.val = 0; return a; }\n"
"static ZgAny zg_any_int(int64_t v) {\n"
"    ZgAny a; a.tag = 0; a.val = (void*)(intptr_t)v; return a;\n"
"}\n"
"static ZgAny zg_any_bool(bool v) {\n"
"    ZgAny a; a.tag = 3; a.val = (void*)(intptr_t)(v ? 1 : 0); return a;\n"
"}\n"
"static ZgAny zg_any_float(double v) {\n"
"    double* p = (double*)malloc(sizeof(double)); *p = v;\n"
"    ZgAny a; a.tag = 1; a.val = (void*)p; return a;\n"
"}\n"
"static ZgAny zg_any_str(const char* s) {\n"
"    size_t n = s ? strlen(s) : 0;\n"
"    char* c = (char*)malloc(n + 1);\n"
"    if (s) memcpy(c, s, n + 1); else c[0] = '\\0';\n"
"    ZgAny a; a.tag = 2; a.val = (void*)c; return a;\n"
"}\n"
"static ZgAny zg_any_list(ZgList l) {\n"
"    ZgList* p = (ZgList*)malloc(sizeof(ZgList)); *p = l;\n"
"    ZgAny a; a.tag = 4; a.val = (void*)p; return a;\n"
"}\n"
"static ZgAny zg_any_arr(ZgIntArr v) {\n"
"    ZgIntArr* p = (ZgIntArr*)malloc(sizeof(ZgIntArr)); *p = v;\n"
"    ZgAny a; a.tag = 5; a.val = (void*)p; return a;\n"
"}\n"
"static ZgAny zg_any_dict(ZgDict d) {\n"
"    ZgDict* p = (ZgDict*)malloc(sizeof(ZgDict)); *p = d;\n"
"    ZgAny a; a.tag = 6; a.val = (void*)p; return a;\n"
"}\n"
"static char* zg_any_to_str(const ZgAny* v) {\n"
"    if (!v || v->tag == -1) { char* r = (char*)malloc(5); strcpy(r, \"null\"); return r; }\n"
"    switch (v->tag) {\n"
"        case 0: return zg_int_to_str((int64_t)(intptr_t)v->val);\n"
"        case 1: return zg_float_to_str(v->val ? *(double*)v->val : 0.0);\n"
"        case 2: return (char*)(v->val ? v->val : (void*)\"\");\n"
"        case 3: { char* r = (char*)malloc(5); strcpy(r, (intptr_t)v->val ? \"true\" : \"false\"); return r; }\n"
"        case 4: return zg_list_to_str((ZgList*)v->val);\n"
"        case 5: return zg_iarr_to_str((ZgIntArr*)v->val);\n"
"        case 6: return zg_dict_to_str((ZgDict*)v->val);\n"
"        default: return zg_int_to_str(0);\n"
"    }\n"
"}\n"
"static int64_t zg_any_as_int(const ZgAny* v) {\n"
"    if (!v || v->tag == -1) return 0;\n"
"    switch (v->tag) {\n"
"        case 1: return (int64_t)*(double*)v->val;\n"
"        case 2: return v->val ? (int64_t)atoi((char*)v->val) : 0;\n"
"        default: return (int64_t)(intptr_t)v->val;\n"
"    }\n"
"}\n"
"static double zg_any_as_float(const ZgAny* v) {\n"
"    if (!v || v->tag == -1) return 0.0;\n"
"    switch (v->tag) {\n"
"        case 0: return (double)(int64_t)(intptr_t)v->val;\n"
"        case 2: return v->val ? atof((char*)v->val) : 0.0;\n"
"        default: return v->val ? *(double*)v->val : 0.0;\n"
"    }\n"
"}\n"
"static char* zg_any_as_str(const ZgAny* v) {\n"
"    if (!v || v->tag == -1) { char* r = (char*)malloc(1); r[0] = '\\0'; return r; }\n"
"    switch (v->tag) {\n"
"        case 0: return zg_int_to_str((int64_t)(intptr_t)v->val);\n"
"        case 1: return zg_float_to_str(v->val ? *(double*)v->val : 0.0);\n"
"        case 2: return (char*)(v->val ? v->val : (void*)\"\");\n"
"        case 3: { char* r = (char*)malloc(5); strcpy(r, (intptr_t)v->val ? \"true\" : \"false\"); return r; }\n"
"        default: return zg_any_to_str(v);\n"
"    }\n"
"}\n"
"static void zg_print_int(int64_t v) { printf(\"%lld\", (long long)v); }\n"
"static void zg_print_float(double v) { printf(\"%g\", v); }\n"
"\n"
"/* ── Generated Zigoorat Code ─────────────────────────────────────── */\n\n";

/* ── Small helpers ───────────────────────────────────────────────── */

static void cg_indent(CodeGen* cg) {
    for (int i = 0; i < cg->indent; i++)
        buf_puts(&cg->out, "    ");
}

int cg_new_temp(CodeGen* cg)  { return cg->temp_count++; }
int cg_new_label(CodeGen* cg) { return cg->label_count++; }

static bool is_array_kind(ZgType* t) {
    return t && (t->kind == TY_INT_ARRAY || t->kind == TY_FIXED_ARRAY);
}

static bool is_2d(ZgType* t) {
    return is_array_kind(t) && t->base && is_array_kind(t->base);
}

const char* cg_type_name(ZgType* t) {
    if (!t) return "void";
    if (is_2d(t)) return "ZgIntArr2D";
    switch (t->kind) {
        case TY_VOID:   return "void";
        case TY_INT:    return "int64_t";
        case TY_FLOAT:  return "double";
        case TY_BOOL:   return "bool";
        case TY_STRING: return "char*";
        case TY_LIST:   return "ZgList";
        case TY_INT_ARRAY:
        case TY_FIXED_ARRAY: return "ZgIntArr";
        case TY_DICT:   return "ZgDict";
        case TY_STRUCT: return t->struct_name ? t->struct_name : "void*";
        case TY_UNION:  return cg_type_name(t->base);   /* union → first member */
        case TY_ANY:    return "ZgAny";
        default:        return "void";
    }
}

/* escape a C string body (no surrounding quotes) */
static void cg_put_cstr_body(CodeGen* cg, const char* s) {
    for (; *s; s++) {
        switch (*s) {
            case '"':  buf_puts(&cg->out, "\\\""); break;
            case '\\': buf_puts(&cg->out, "\\\\"); break;
            case '\n': buf_puts(&cg->out, "\\n");  break;
            case '\t': buf_puts(&cg->out, "\\t");  break;
            case '\r': break;
            default:   buf_putc(&cg->out, *s);     break;
        }
    }
}

/* escape and emit a complete C string literal */
static void cg_put_cstr(CodeGen* cg, const char* s) {
    buf_putc(&cg->out, '"');
    cg_put_cstr_body(cg, s);
    buf_putc(&cg->out, '"');
}

/* ── Type inference (best-effort, feeds code generation) ─────────── */

static ZgType *g_t_int, *g_t_float, *g_t_bool, *g_t_string, *g_t_list,
             *g_t_iarr, *g_t_dict, *g_t_any;

static void init_infer_types(void) {
    if (g_t_int) return;
    g_t_int    = calloc(1, sizeof(ZgType)); g_t_int->kind    = TY_INT;
    g_t_float  = calloc(1, sizeof(ZgType)); g_t_float->kind  = TY_FLOAT;
    g_t_bool   = calloc(1, sizeof(ZgType)); g_t_bool->kind   = TY_BOOL;
    g_t_string = calloc(1, sizeof(ZgType)); g_t_string->kind = TY_STRING;
    g_t_list   = calloc(1, sizeof(ZgType)); g_t_list->kind   = TY_LIST;
    g_t_iarr   = calloc(1, sizeof(ZgType)); g_t_iarr->kind   = TY_INT_ARRAY;
    g_t_dict   = calloc(1, sizeof(ZgType)); g_t_dict->kind   = TY_DICT;
    g_t_any    = calloc(1, sizeof(ZgType)); g_t_any->kind    = TY_ANY;
}

static bool is_stringish(ZgType* t) {
    return t && (t->kind == TY_STRING || t->kind == TY_LIST || t->kind == TY_DICT);
}

static ZgStruct* find_struct(CodeGen* cg, const char* name) {
    if (!name) return NULL;
    ZgSymbol* s = sym_lookup(&cg->symtab, name);
    return (s && s->kind == SYM_STRUCT) ? s->struct_def : NULL;
}

static ZgFunc* find_method(ZgStruct* s, const char* name) {
    if (!s) return NULL;
    for (int i = 0; i < s->method_count; i++)
        if (strcmp(s->methods[i]->name, name) == 0)
            return s->methods[i];
    return NULL;
}

static ZgType* struct_field_type(ZgStruct* s, const char* field) {
    if (!s) return NULL;
    for (int i = 0; i < s->field_count; i++)
        if (strcmp(s->fields[i].name, field) == 0)
            return s->fields[i].type;
    return NULL;
}

static ZgType* infer_raw(CodeGen* cg, ZgExpr* e);

/* unwrap unions so callers see the concrete type */
static ZgType* norm_type(ZgType* t) {
    while (t && t->kind == TY_UNION && t->base) t = t->base;
    return t;
}

static ZgType* infer_type(CodeGen* cg, ZgExpr* e) {
    return norm_type(infer_raw(cg, e));
}

static ZgType* infer_raw(CodeGen* cg, ZgExpr* e) {
    init_infer_types();
    if (!e) return g_t_int;

    switch (e->kind) {
        case EXPR_INT_LIT:    return g_t_int;
        case EXPR_FLOAT_LIT:  return g_t_float;
        case EXPR_STRING_LIT: return g_t_string;
        case EXPR_BOOL_LIT:   return g_t_bool;
        case EXPR_INTERP:     return g_t_string;
        case EXPR_LIST_LIT:   return g_t_list;
        case EXPR_NIL:        return g_t_any;    /* Nil is a null any */
        case EXPR_THIS:
            if (cg->current_struct) {
                ZgType* t = calloc(1, sizeof(ZgType));
                t->kind = TY_STRUCT; t->struct_name = cg->current_struct->name;
                return t;
            }
            return g_t_int;

        case EXPR_IDENT: {
            ZgSymbol* s = sym_lookup(&cg->symtab, e->name);
            if (s && s->type) return s->type;
            return g_t_int;
        }

        case EXPR_STRUCT_INIT: {
            ZgStruct* st = find_struct(cg, e->name);
            ZgType* t = calloc(1, sizeof(ZgType));
            t->kind = TY_STRUCT;
            t->struct_name = st ? st->name : e->name;
            return t;
        }

        case EXPR_MEMBER: {
            ZgType* lt = infer_type(cg, e->left);
            if (lt->kind == TY_STRUCT)
                return struct_field_type(find_struct(cg, lt->struct_name), e->name);
            if (e->left->kind == EXPR_THIS && cg->current_struct)
                return struct_field_type(cg->current_struct, e->name);
            return g_t_int;
        }

        case EXPR_INDEX: {
            ZgType* bt = infer_type(cg, e->left);
            if (e->index == NULL) {           /* bare [:...] slice */
                if (is_2d(bt)) return g_t_iarr;
                return bt ? bt : g_t_int;
            }
            if (e->operand != NULL && strcmp(e->op, ":") == 0) {
                /* full slice [a:b] — result has the base's type */
                return bt ? bt : g_t_int;
            }
            if (bt && bt->kind == TY_STRING)  return g_t_string; /* s[i] */
            if (bt && bt->kind == TY_LIST)    return g_t_any;    /* l[i] → any */
            if (is_2d(bt))       return g_t_int;
            if (bt && bt->kind == TY_DICT)    return g_t_any;    /* d[k] → any */
            if (is_array_kind(bt))
                return bt->base ? bt->base : g_t_int;
            return g_t_int;
        }

        case EXPR_CALL: {
            if (e->left) {                     /* method call */
                ZgType* lt = infer_type(cg, e->left);
                if (lt->kind == TY_STRUCT) {
                    ZgFunc* m = find_method(find_struct(cg, lt->struct_name), e->name);
                    if (m && m->return_type) return m->return_type;
                }
                if (is_array_kind(lt) && lt->base) return lt->base;
                return g_t_int;
            }
            if (strcmp(e->name, "len") == 0) return g_t_int;
            if (strcmp(e->name, "sum") == 0) return g_t_float; /* returns double */
            ZgSymbol* s = sym_lookup(&cg->symtab, e->name);
            if (s && s->func_def && s->func_def->return_type)
                return s->func_def->return_type;
            return g_t_int;
        }

        case EXPR_UNARY:
            if (strcmp(e->op, "as") == 0 && e->type)
                return e->type;               /* cast result type */
            return infer_type(cg, e->operand);

        case EXPR_POSTFIX:
            return infer_type(cg, e->operand);

        case EXPR_BINARY: {
            const char* op = e->op;
            if (strcmp(op, "?") == 0)
                return infer_type(cg, e->right);
            if (strcmp(op, "==") == 0 || strcmp(op, "!=") == 0 ||
                strcmp(op, "<")  == 0 || strcmp(op, ">")  == 0 ||
                strcmp(op, "<=") == 0 || strcmp(op, ">=") == 0 ||
                strcmp(op, "&&") == 0 || strcmp(op, "||") == 0)
                return g_t_bool;

            ZgType* lt = infer_type(cg, e->left);
            ZgType* rt = infer_type(cg, e->right);
            if (strcmp(op, "+") == 0 && (is_stringish(lt) || is_stringish(rt)))
                return g_t_string;
            if (lt && lt->kind == TY_FLOAT) return g_t_float;
            if (rt && rt->kind == TY_FLOAT) return g_t_float;
            return g_t_int;
        }

        default:
            return g_t_int;
    }
}

/* ── Forward declarations ────────────────────────────────────────── */
/* (cg_gen_expr / cg_gen_stmt are declared in codegen.h) */

static void cg_gen_list_to_str(CodeGen* cg, ZgExpr* e);

/* Emit an expression as a char* (string conversion when needed) */
static void cg_gen_str_expr(CodeGen* cg, ZgExpr* e) {
    ZgType* t = infer_type(cg, e);
    switch (t->kind) {
        case TY_STRING:
            if (e->kind == EXPR_STRING_LIT) cg_put_cstr(cg, e->str_val ? e->str_val : "");
            else cg_gen_expr(cg, e);
            break;
        case TY_INT:
            buf_puts(&cg->out, "zg_int_to_str(");
            cg_gen_expr(cg, e);
            buf_putc(&cg->out, ')');
            break;
        case TY_FLOAT:
            buf_puts(&cg->out, "zg_float_to_str(");
            cg_gen_expr(cg, e);
            buf_putc(&cg->out, ')');
            break;
        case TY_BOOL:
            buf_puts(&cg->out, "((");
            cg_gen_expr(cg, e);
            buf_puts(&cg->out, ") ? \"true\" : \"false\")");
            break;
        case TY_LIST:
            cg_gen_list_to_str(cg, e);
            break;
        case TY_ANY: {
            int t2 = cg_new_temp(cg);
            buf_printf(&cg->out, "({ ZgAny _an%d = ", t2);
            cg_gen_expr(cg, e);
            buf_printf(&cg->out, "; zg_any_to_str(&_an%d); })", t2);
            break;
        }
        case TY_DICT: {
            int t2 = cg_new_temp(cg);
            buf_printf(&cg->out, "({ ZgDict _dr%d = ", t2);
            cg_gen_expr(cg, e);
            buf_printf(&cg->out, "; zg_dict_to_str(&_dr%d); })", t2);
            break;
        }
        default:
            cg_gen_expr(cg, e);
            break;
    }
}

/* Box any expression into a ZgAny based on its inferred type.
   If the expression is already a ZgAny, emit it unchanged. */
static void cg_gen_box_any(CodeGen* cg, ZgExpr* e) {
    ZgType* t = infer_type(cg, e);
    if (t && t->kind == TY_ANY) { cg_gen_expr(cg, e); return; }

    const char* fn_name;
    switch (t ? t->kind : TY_INT) {
        case TY_FLOAT:     fn_name = "zg_any_float"; break;
        case TY_STRING:    fn_name = "zg_any_str";   break;
        case TY_BOOL:      fn_name = "zg_any_bool";  break;
        case TY_LIST:      fn_name = "zg_any_list";  break;
        case TY_DICT:      fn_name = "zg_any_dict";  break;
        case TY_INT_ARRAY:
        case TY_FIXED_ARRAY: fn_name = "zg_any_arr"; break;
        default:           fn_name = "zg_any_int";   break;  /* int & fallback */
    }
    buf_printf(&cg->out, "%s(", fn_name);
    cg_gen_expr(cg, e);
    buf_putc(&cg->out, ')');
}

static void cg_gen_list_to_str(CodeGen* cg, ZgExpr* e) {
    int t = cg_new_temp(cg);
    buf_printf(&cg->out, "({ ZgList _lt%d = ", t);
    cg_gen_expr(cg, e);
    buf_printf(&cg->out, "; zg_list_to_str(&_lt%d); })", t);
}

/* Emit "(value, tag)" for zg_list_push / zg_list_append.
   Tags match the ZgAny convention: 0 int, 1 float, 2 string, 3 bool,
   4 list, 5 int[], 6 dict — nested collections are heap-boxed copies. */
static void cg_gen_tagged(CodeGen* cg, ZgExpr* e) {
    ZgType* t = infer_type(cg, e);
    switch (t->kind) {
        case TY_FLOAT:
            buf_puts(&cg->out, "({ double* _b = (double*)malloc(sizeof(double)); *_b = ");
            cg_gen_expr(cg, e);
            buf_puts(&cg->out, "; (void*)_b; }), 1");
            break;
        case TY_STRING:
            buf_puts(&cg->out, "(void*)");
            cg_gen_expr(cg, e);
            buf_puts(&cg->out, ", 2");
            break;
        case TY_BOOL:
            buf_puts(&cg->out, "(void*)(intptr_t)(");
            cg_gen_expr(cg, e);
            buf_puts(&cg->out, "), 3");
            break;
        case TY_LIST:
            buf_puts(&cg->out,
                "({ ZgList* _b = (ZgList*)malloc(sizeof(ZgList)); *_b = ");
            cg_gen_expr(cg, e);
            buf_puts(&cg->out, "; (void*)_b; }), 4");
            break;
        case TY_DICT:
            buf_puts(&cg->out,
                "({ ZgDict* _b = (ZgDict*)malloc(sizeof(ZgDict)); *_b = ");
            cg_gen_expr(cg, e);
            buf_puts(&cg->out, "; (void*)_b; }), 6");
            break;
        case TY_INT_ARRAY:
        case TY_FIXED_ARRAY:
            buf_puts(&cg->out,
                "({ ZgIntArr* _b = (ZgIntArr*)malloc(sizeof(ZgIntArr)); *_b = ");
            cg_gen_expr(cg, e);
            buf_puts(&cg->out, "; (void*)_b; }), 5");
            break;
        default: /* int and fallback */
            buf_puts(&cg->out, "(void*)(intptr_t)(");
            cg_gen_expr(cg, e);
            buf_puts(&cg->out, "), 0");
            break;
    }
}

/* Unbox a ZgAny expression into the concrete target type. */
static void cg_gen_unbox_any(CodeGen* cg, ZgExpr* e, ZgType* target) {
    int t2 = cg_new_temp(cg);
    buf_printf(&cg->out, "({ ZgAny _u%d = ", t2);
    cg_gen_expr(cg, e);
    const char* call;
    switch (target->kind) {
        case TY_FLOAT:  call = "zg_any_as_float"; break;
        case TY_STRING: call = "zg_any_as_str";   break;
        case TY_BOOL:   call = NULL;              break;  /* special below */
        default:        call = "zg_any_as_int";   break;  /* int & fallback */
    }
    if (call) buf_printf(&cg->out, "; %s(&_u%d); })", call, t2);
    else      buf_printf(&cg->out, "; (zg_any_as_int(&_u%d) != 0); })", t2);
}

/* Emit a boxed ZgAny* value for a ZgDict entry.
   Dict values are stored tagged (like 'any'), so reads can unbox
   honestly via zg_dict_get_any / value iteration.
   Shared by 'd[k] = v' assignments and 'd.add(k, v)' calls. */
static void cg_gen_dict_value(CodeGen* cg, ZgExpr* v, ZgType* vtype) {
    (void)vtype;   /* plain 'dict' — values are dynamically tagged */
    buf_puts(&cg->out,
        "({ ZgAny* _db = (ZgAny*)malloc(sizeof(ZgAny)); *_db = ");
    cg_gen_box_any(cg, v);
    buf_puts(&cg->out, "; (void*)_db; })");
}

/* Emit "<vtype> <name> = <unbox of ZgAny variable ev>;" for a loop
   variable declared against a tagged value (list element / dict value).
   ev is the BARE temp name (e.g. "_e3"); the helper adds '&' as needed. */
static void cg_gen_unbox_loop_var(CodeGen* cg, const char* vname,
                                  const char* ev, ZgType* decl_t) {
    const char* vtype = (decl_t && decl_t->kind != TY_VOID)
                      ? cg_type_name(decl_t) : "int64_t";
    cg_indent(cg);
    buf_printf(&cg->out, "%s %s = ", vtype, vname);
    if (decl_t && decl_t->kind == TY_FLOAT)
        buf_printf(&cg->out, "zg_any_as_float(&%s);\n", ev);
    else if (decl_t && decl_t->kind == TY_STRING)
        buf_printf(&cg->out, "zg_any_as_str(&%s);\n", ev);
    else if (decl_t && decl_t->kind == TY_BOOL)
        buf_printf(&cg->out, "(zg_any_as_int(&%s) != 0);\n", ev);
    else if (decl_t && decl_t->kind == TY_ANY)
        buf_printf(&cg->out, "%s;\n", ev);
    else
        buf_printf(&cg->out, "zg_any_as_int(&%s);\n", ev);  /* int & fallback */
}

/* Emit a condition suitable for C if/while (containers → length check).
   Produces a balanced expression; callers add their own wrapping parens. */
static void cg_gen_cond(CodeGen* cg, ZgExpr* cond) {
    ZgType* t = infer_type(cg, cond);
    if (t && (t->kind == TY_LIST || t->kind == TY_DICT ||
              is_array_kind(t) || is_2d(t))) {
        buf_puts(&cg->out, "(");
        cg_gen_expr(cg, cond);
        buf_puts(&cg->out, ").len > 0");
    } else {
        cg_gen_expr(cg, cond);
    }
}

/* ── Call codegen ────────────────────────────────────────────────── */

static void cg_gen_call(CodeGen* cg, ZgExpr* e) {
    const char* name = e->name;

    /* built-in: zignt — print every argument */
    if (strcmp(name, "zignt") == 0) {
        for (int i = 0; i < e->arg_count; i++) {
            if (i > 0) buf_putc(&cg->out, ';');
            ZgType* t = infer_type(cg, e->args[i]);
            buf_puts(&cg->out, " printf(\"%s\", ");
            if (t->kind == TY_LIST) cg_gen_list_to_str(cg, e->args[i]);
            else                    cg_gen_str_expr(cg, e->args[i]);
            buf_putc(&cg->out, ')');
        }
        return;
    }

    /* built-in: zigint */
    if (strcmp(name, "zigint") == 0) {
        if (e->arg_count > 0) {
            ZgType* t = infer_type(cg, e->args[0]);
            if (t->kind == TY_STRING || t->kind == TY_LIST ||
                t->kind == TY_ANY  || t->kind == TY_DICT) {
                buf_puts(&cg->out, "printf(\"%s\", ");
                cg_gen_str_expr(cg, e->args[0]);
                buf_puts(&cg->out, ")");
            } else if (t->kind == TY_FLOAT) {
                buf_puts(&cg->out, "zg_print_float(");
                cg_gen_expr(cg, e->args[0]);
                buf_putc(&cg->out, ')');
            } else {
                buf_puts(&cg->out, "zg_print_int(");
                cg_gen_expr(cg, e->args[0]);
                buf_putc(&cg->out, ')');
            }
        }
        return;
    }

    /* built-in: zthrow([message]) — raise a catchable error */
    if (strcmp(name, "zthrow") == 0 && !e->left) {
        buf_puts(&cg->out, "zg_throw(");
        if (e->arg_count > 0) cg_gen_str_expr(cg, e->args[0]);
        else buf_puts(&cg->out, "\"error\"");
        buf_putc(&cg->out, ')');
        return;
    }

    /* built-in: assert(cond) / assert(cond, "message")
       throws a catchable error (uncaught → stderr + exit 1) */
    if (strcmp(name, "assert") == 0 && e->arg_count > 0 && !e->left) {
        buf_puts(&cg->out, "do { if (!(");
        cg_gen_cond(cg, e->args[0]);
        buf_puts(&cg->out, ")) zg_throw(");
        if (e->arg_count > 1 && e->args[1]->kind == EXPR_STRING_LIT) {
            buf_puts(&cg->out, "\"assert failed: ");
            cg_put_cstr_body(cg, e->args[1]->str_val);
            buf_putc(&cg->out, '"');
        } else {
            buf_puts(&cg->out, "\"assert failed\"");
        }
        buf_puts(&cg->out, "); } while(0)");
        return;
    }

    /* built-in: len */
    if (strcmp(name, "len") == 0 && e->arg_count > 0) {
        ZgExpr* a = e->args[0];
        if (a->kind == EXPR_INDEX && a->index == NULL && a->left) {
            /* slice: m[:] */
            ZgType* bt = infer_type(cg, a->left);
            if (is_2d(bt)) {
                buf_puts(&cg->out, "zg_i2d_cols(&");
                cg_gen_expr(cg, a->left);
                buf_puts(&cg->out, ")");
            } else {
                buf_puts(&cg->out, "(");
                cg_gen_expr(cg, a->left);
                buf_puts(&cg->out, ").len");
            }
            return;
        }
        ZgType* t = infer_type(cg, a);
        if (t->kind == TY_STRING) {
            buf_puts(&cg->out, "((int64_t)strlen(");
            cg_gen_expr(cg, a);
            buf_puts(&cg->out, "))");
        } else {
            buf_puts(&cg->out, "(");
            cg_gen_expr(cg, a);
            buf_puts(&cg->out, ").len");
        }
        return;
    }

    /* built-in: sum */
    if (strcmp(name, "sum") == 0 && e->arg_count > 0) {
        ZgExpr* a = e->args[0];
        ZgType* t = infer_type(cg, a);
        int tp = cg_new_temp(cg);
        if (t->kind == TY_LIST) {
            buf_printf(&cg->out, "({ ZgList _s%d = ", tp);
            cg_gen_expr(cg, a);
            buf_printf(&cg->out, "; double _r = 0; ");
            buf_printf(&cg->out, "for (int64_t _i = 0; _i < _s%d.len; _i++) ", tp);
            buf_printf(&cg->out, "if (_s%d.tags[_i] == 0) _r += (double)(intptr_t)_s%d.data[_i]; ", tp, tp);
            buf_printf(&cg->out, "_r; })");
        } else {
            buf_printf(&cg->out, "({ ZgIntArr _s%d = ", tp);
            cg_gen_expr(cg, a);
            buf_printf(&cg->out, "; double _r = 0; ");
            buf_printf(&cg->out, "for (int64_t _i = 0; _i < _s%d.len; _i++) _r += (double)_s%d.data[_i]; ", tp, tp);
            buf_printf(&cg->out, "_r; })");
        }
        return;
    }

    /* method call: obj.method(args) */
    if (e->left) {
        ZgType* lt = infer_type(cg, e->left);

        /* list.append(x) */
        if (lt->kind == TY_LIST && strcmp(name, "append") == 0 && e->arg_count > 0) {
            buf_puts(&cg->out, "zg_list_append(&");
            cg_gen_expr(cg, e->left);
            buf_puts(&cg->out, ", ");
            cg_gen_tagged(cg, e->args[0]);
            buf_putc(&cg->out, ')');
            return;
        }

        /* dict.add(key, value) — the dictionary counterpart of append */
        if (lt->kind == TY_DICT && strcmp(name, "add") == 0 && e->arg_count >= 2) {
            buf_puts(&cg->out, "zg_dict_set(&");
            cg_gen_expr(cg, e->left);
            buf_puts(&cg->out, ", ");
            cg_gen_expr(cg, e->args[0]);
            buf_puts(&cg->out, ", ");
            cg_gen_dict_value(cg, e->args[1], lt->second);
            buf_putc(&cg->out, ')');
            return;
        }

        /* struct method */
        if (lt->kind == TY_STRUCT) {
            ZgStruct* st = find_struct(cg, lt->struct_name);
            if (find_method(st, name)) {
                buf_printf(&cg->out, "%s_%s(&", st->name, name);
                cg_gen_expr(cg, e->left);
                for (int i = 0; i < e->arg_count; i++) {
                    buf_puts(&cg->out, ", ");
                    cg_gen_expr(cg, e->args[i]);
                }
                buf_putc(&cg->out, ')');
                return;
            }
        }

        /* fallback: best effort */
        cg_gen_expr(cg, e->left);
        buf_printf(&cg->out, ".%s(", name);
        for (int i = 0; i < e->arg_count; i++) {
            if (i) buf_puts(&cg->out, ", ");
            cg_gen_expr(cg, e->args[i]);
        }
        buf_putc(&cg->out, ')');
        return;
    }

    /* free function call (zg_ prefix avoids C library collisions) */
    if (strcmp(name, "main") == 0) {
        buf_puts(&cg->out, "zg_main");
    } else {
        buf_printf(&cg->out, "zgfn_%s", name);
    }
    buf_putc(&cg->out, '(');
    for (int i = 0; i < e->arg_count; i++) {
        if (i > 0) buf_puts(&cg->out, ", ");
        cg_gen_expr(cg, e->args[i]);
    }
    buf_putc(&cg->out, ')');
}

/* ── Interpolated string codegen ─────────────────────────────────── */

static void cg_gen_interp(CodeGen* cg, ZgExpr* e) {
    if (e->interp_count == 0) { cg_put_cstr(cg, ""); return; }

    /* single text-only part → plain literal */
    if (e->interp_count == 1 && !e->interp_parts[0].expr) {
        cg_put_cstr(cg, e->interp_parts[0].text);
        return;
    }

    /* chain parts with zg_concat using statement-expression temps */
    int cur = cg_new_temp(cg);
    buf_printf(&cg->out, "({ char* _ip%d = ", cur);
    if (e->interp_parts[0].expr) cg_gen_str_expr(cg, e->interp_parts[0].expr);
    else cg_put_cstr(cg, e->interp_parts[0].text);
    buf_putc(&cg->out, ';');

    for (int i = 1; i < e->interp_count; i++) {
        int t = cg_new_temp(cg);
        buf_printf(&cg->out, " char* _ip%d = zg_concat(_ip%d, ", t, cur);
        if (e->interp_parts[i].expr) cg_gen_str_expr(cg, e->interp_parts[i].expr);
        else cg_put_cstr(cg, e->interp_parts[i].text);
        buf_puts(&cg->out, ");");
        cur = t;
    }
    buf_printf(&cg->out, " _ip%d; })", cur);
}

/* ── Expression codegen ──────────────────────────────────────────── */

void cg_gen_expr(CodeGen* cg, ZgExpr* expr) {
    if (!expr) { buf_puts(&cg->out, "0"); return; }

    switch (expr->kind) {
        case EXPR_INT_LIT:
            buf_printf(&cg->out, "%lldLL", (long long)expr->int_val);
            break;

        case EXPR_FLOAT_LIT:
            buf_printf(&cg->out, "%g", expr->float_val);
            break;

        case EXPR_STRING_LIT:
            cg_put_cstr(cg, expr->str_val ? expr->str_val : "");
            break;

        case EXPR_BOOL_LIT:
            buf_puts(&cg->out, expr->bool_val ? "true" : "false");
            break;

        case EXPR_IDENT:
            buf_puts(&cg->out, expr->name);
            break;

        case EXPR_THIS:
            buf_puts(&cg->out, "self");
            break;

        case EXPR_NIL:
            buf_puts(&cg->out, "zg_any_null()");
            break;

        case EXPR_INTERP:
            cg_gen_interp(cg, expr);
            break;

        case EXPR_BINARY: {
            const char* op = expr->op;

            /* ternary if-expression: if c [a] else [b] */
            if (strcmp(op, "?") == 0) {
                buf_puts(&cg->out, "((");
                cg_gen_cond(cg, expr->left);   /* containers → .len > 0 */
                buf_puts(&cg->out, ") ? (");
                cg_gen_expr(cg, expr->right);
                buf_puts(&cg->out, ") : (");
                if (expr->operand) cg_gen_expr(cg, expr->operand);
                else buf_putc(&cg->out, '0');
                buf_puts(&cg->out, "))");
                return;
            }

            ZgType* lt = infer_type(cg, expr->left);
            ZgType* rt = infer_type(cg, expr->right);

            /* string concatenation with + */
            if (strcmp(op, "+") == 0 && (is_stringish(lt) || is_stringish(rt))) {
                buf_puts(&cg->out, "zg_concat(");
                cg_gen_str_expr(cg, expr->left);
                buf_puts(&cg->out, ", ");
                cg_gen_str_expr(cg, expr->right);
                buf_putc(&cg->out, ')');
                return;
            }

            /* string equality */
            if ((strcmp(op, "==") == 0 || strcmp(op, "!=") == 0) &&
                lt->kind == TY_STRING && rt->kind == TY_STRING) {
                buf_printf(&cg->out, "(strcmp(");
                cg_gen_expr(cg, expr->left);
                buf_puts(&cg->out, ", ");
                cg_gen_expr(cg, expr->right);
                buf_printf(&cg->out, ") %s 0)", strcmp(op, "==") == 0 ? "==" : "!=");
                return;
            }

            /* checked integer division / modulo → catchable error */
            if ((strcmp(op, "/") == 0 || strcmp(op, "%") == 0) &&
                lt->kind == TY_INT && rt->kind == TY_INT) {
                /* warning: constant zero divisor */
                if (expr->right->kind == EXPR_INT_LIT &&
                    expr->right->int_val == 0)
                    srcdiag_report(&cg->diag, "warning", cg->filename,
                                   expr->loc.line, expr->loc.col,
                                   "constant division by zero — this will "
                                   "throw at runtime (catchable with ztry)",
                                   "/", 1);
                buf_puts(&cg->out,
                         strcmp(op, "/") == 0 ? "zg_idiv(" : "zg_imod(");
                cg_gen_expr(cg, expr->left);
                buf_puts(&cg->out, ", ");
                cg_gen_expr(cg, expr->right);
                buf_putc(&cg->out, ')');
                break;
            }

            buf_putc(&cg->out, '(');
            cg_gen_expr(cg, expr->left);
            buf_printf(&cg->out, " %s ", op);
            cg_gen_expr(cg, expr->right);
            buf_putc(&cg->out, ')');
            break;
        }

        case EXPR_UNARY:
            /* type cast: x as T */
            if (strcmp(expr->op, "as") == 0 && expr->type) {
                ZgType* from = infer_type(cg, expr->operand);
                ZgType* to   = expr->type;

                /* x as any → box by source type */
                if (to->kind == TY_ANY) {
                    cg_gen_box_any(cg, expr->operand);
                    break;
                }

                /* any as T → runtime unbox (single evaluation via temp) */
                if (from && from->kind == TY_ANY) {
                    int t2 = cg_new_temp(cg);
                    const char* unbox = "zg_any_as_int";
                    if (to->kind == TY_FLOAT) unbox = "zg_any_as_float";
                    else if (to->kind == TY_STRING) unbox = "zg_any_as_str";
                    buf_printf(&cg->out, "({ ZgAny _ac%d = ", t2);
                    cg_gen_expr(cg, expr->operand);
                    if (to->kind == TY_BOOL) {
                        buf_printf(&cg->out,
                            "; (%s(&_ac%d) != 0); })", unbox, t2);
                    } else {
                        buf_printf(&cg->out, "; %s(&_ac%d); })", unbox, t2);
                    }
                    break;
                }

                /* numeric casts pass straight through to C */
                if (to->kind == TY_STRING) {
                    if (from && from->kind == TY_INT) {
                        buf_puts(&cg->out, "zg_int_to_str(");
                        cg_gen_expr(cg, expr->operand);
                        buf_putc(&cg->out, ')');
                    } else if (from && from->kind == TY_FLOAT) {
                        buf_puts(&cg->out, "zg_float_to_str(");
                        cg_gen_expr(cg, expr->operand);
                        buf_putc(&cg->out, ')');
                    } else if (from && from->kind == TY_BOOL) {
                        buf_puts(&cg->out, "((");
                        cg_gen_expr(cg, expr->operand);
                        buf_puts(&cg->out, ") ? \"true\" : \"false\")");
                    } else {
                        cg_gen_expr(cg, expr->operand);   /* already string */
                    }
                } else {
                    buf_printf(&cg->out, "((%s)", cg_type_name(to));
                    cg_gen_expr(cg, expr->operand);
                    buf_putc(&cg->out, ')');
                }
                break;
            }
            /* ~x, ++x, --x, -x, !x pass through to C */
            buf_printf(&cg->out, "(%s", expr->op);
            cg_gen_expr(cg, expr->operand);
            buf_putc(&cg->out, ')');
            break;

        case EXPR_POSTFIX:
            buf_printf(&cg->out, "(");
            cg_gen_expr(cg, expr->operand);
            buf_printf(&cg->out, "%s)", expr->op);
            break;

        case EXPR_CALL:
            cg_gen_call(cg, expr);
            break;

        case EXPR_MEMBER:
            if (expr->left && expr->left->kind == EXPR_THIS)
                buf_printf(&cg->out, "self%s%s",
                           cg->self_is_ptr ? "->" : ".", expr->name);
            else {
                cg_gen_expr(cg, expr->left);
                buf_printf(&cg->out, ".%s", expr->name);
            }
            break;

        case EXPR_INDEX: {
            ZgExpr* base = expr->left;
            if (!base) { buf_puts(&cg->out, "0"); break; }

            /* slice chain on 2-D: m[:][i] → row 0, element i (pattern 5) */
            if (base->kind == EXPR_INDEX && base->index == NULL &&
                is_2d(infer_type(cg, base->left))) {
                buf_puts(&cg->out, "zg_i2d_get(&");
                cg_gen_expr(cg, base->left);
                buf_puts(&cg->out, ", 0, ");
                cg_gen_expr(cg, expr->index);
                buf_putc(&cg->out, ')');
                break;
            }

            ZgType* bt = infer_type(cg, base);

            if (expr->index == NULL) {           /* bare [:...] — degenerate */
                cg_gen_expr(cg, base);
                break;
            }

            /* full slice [a:b] */
            if (expr->operand != NULL && strcmp(expr->op, ":") == 0) {
                if (bt && bt->kind == TY_STRING) {
                    buf_puts(&cg->out, "zg_str_slice(");
                    cg_gen_expr(cg, base);
                    buf_puts(&cg->out, ", ");
                    cg_gen_expr(cg, expr->index);
                    buf_puts(&cg->out, ", ");
                    cg_gen_expr(cg, expr->operand);
                    buf_putc(&cg->out, ')');
                } else if (is_array_kind(bt)) {
                    buf_puts(&cg->out, "zg_iarr_slice(&");
                    cg_gen_expr(cg, base);
                    buf_puts(&cg->out, ", ");
                    cg_gen_expr(cg, expr->index);
                    buf_puts(&cg->out, ", ");
                    cg_gen_expr(cg, expr->operand);
                    buf_putc(&cg->out, ')');
                } else {
                    cg_gen_expr(cg, base);       /* best effort */
                }
                break;
            }

            /* string indexing: s[i] → 1-char string */
            if (bt && bt->kind == TY_STRING) {
                buf_puts(&cg->out, "zg_char_at(");
                cg_gen_expr(cg, base);
                buf_puts(&cg->out, ", ");
                cg_gen_expr(cg, expr->index);
                buf_putc(&cg->out, ')');
                break;
            }

            if (is_2d(bt)) {
                buf_puts(&cg->out, "zg_i2d_get(&");
                cg_gen_expr(cg, base);
                buf_puts(&cg->out, ", ");
                cg_gen_expr(cg, expr->index);
                buf_puts(&cg->out, ", 0)");
                break;
            }

            /* list element read → ZgAny (tag-aware, out-of-range → null) */
            if (bt && bt->kind == TY_LIST) {
                int t2 = cg_new_temp(cg);
                buf_printf(&cg->out, "({ ZgList _lr%d = ", t2);
                cg_gen_expr(cg, base);
                buf_printf(&cg->out, "; zg_list_get(&_lr%d, ", t2);
                cg_gen_expr(cg, expr->index);
                buf_puts(&cg->out, "); })");
                break;
            }

            if (bt && bt->kind == TY_DICT) {
                /* tagged read — dict values are stored as ZgAny, so the
                   read yields an any (missing key → null) */
                buf_puts(&cg->out, "zg_dict_get_any(&");
                cg_gen_expr(cg, base);
                buf_puts(&cg->out, ", ");
                cg_gen_expr(cg, expr->index);
                buf_putc(&cg->out, ')');
                break;
            }

            if (is_array_kind(bt)) {
                buf_puts(&cg->out, "(");
                cg_gen_expr(cg, base);
                buf_puts(&cg->out, ").data[");
                cg_gen_expr(cg, expr->index);
                buf_puts(&cg->out, "]");
                break;
            }

            /* generic */
            cg_gen_expr(cg, base);
            buf_putc(&cg->out, '[');
            cg_gen_expr(cg, expr->index);
            buf_putc(&cg->out, ']');
            break;
        }

        case EXPR_LIST_LIT: {
            buf_puts(&cg->out, "({ ZgList _ll = zg_list_new(); ");
            for (int i = 0; i < expr->elem_count; i++) {
                buf_puts(&cg->out, "zg_list_push(&_ll, ");
                cg_gen_tagged(cg, expr->elements[i]);
                buf_puts(&cg->out, "); ");
            }
            buf_puts(&cg->out, "_ll; })");
            break;
        }

        case EXPR_ARRAY_LIT: {
            buf_printf(&cg->out, "({ ZgIntArr _al = zg_int_arr_new(%d); ",
                       expr->elem_count > 0 ? expr->elem_count : 4);
            for (int i = 0; i < expr->elem_count; i++) {
                buf_puts(&cg->out, "zg_int_arr_push(&_al, ");
                cg_gen_expr(cg, expr->elements[i]);
                buf_puts(&cg->out, "); ");
            }
            buf_puts(&cg->out, "_al; })");
            break;
        }

        case EXPR_STRUCT_INIT: {
            ZgStruct* st = find_struct(cg, expr->name);
            ZgFunc* init = st ? find_method(st, "_init") : NULL;
            buf_printf(&cg->out, "%s_new(", expr->name);
            if (init) {
                /* match values to _init params by name; default the rest */
                bool first = true;
                for (int i = 0; i < init->param_count; i++) {
                    const char* pn = init->params[i].name;
                    if (strcmp(pn, "this") == 0) continue;
                    if (!first) buf_puts(&cg->out, ", ");
                    first = false;
                    bool found = false;
                    for (int j = 0; j < expr->field_count; j++) {
                        if (strcmp(expr->field_names[j], pn) == 0) {
                            /* box the value when the param takes 'any' */
                            ZgType* ppt = norm_type(init->params[i].type);
                            if (ppt && ppt->kind == TY_ANY)
                                cg_gen_box_any(cg, expr->field_values[j]);
                            else
                                cg_gen_expr(cg, expr->field_values[j]);
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        ZgType* pt = norm_type(init->params[i].type);
                        if (!pt || pt->kind == TY_INT)         buf_puts(&cg->out, "0");
                        else if (pt->kind == TY_FLOAT)         buf_puts(&cg->out, "0.0");
                        else if (pt->kind == TY_BOOL)          buf_puts(&cg->out, "false");
                        else if (pt->kind == TY_STRING)        buf_puts(&cg->out, "\"\"");
                        else if (pt->kind == TY_LIST)          buf_puts(&cg->out, "zg_list_new()");
                        else if (pt->kind == TY_DICT)          buf_puts(&cg->out, "zg_dict_new()");
                        else if (pt->kind == TY_ANY)           buf_puts(&cg->out, "zg_any_null()");
                        else if (is_2d(pt))                    buf_puts(&cg->out, "zg_i2d_new(4)");
                        else if (is_array_kind(pt))            buf_puts(&cg->out, "zg_int_arr_new(0)");
                        else                                   buf_puts(&cg->out, "0");
                    }
                }
            } else {
                for (int i = 0; i < expr->field_count; i++) {
                    if (i > 0) buf_puts(&cg->out, ", ");
                    cg_gen_expr(cg, expr->field_values[i]);
                }
            }
            buf_putc(&cg->out, ')');
            break;
        }

        default:
            buf_puts(&cg->out, "0");
            break;
    }
}

/* ── Statement codegen ───────────────────────────────────────────── */

static const char* cg_default_init(ZgType* t) {
    if (!t) return "0";
    switch (t->kind) {
        case TY_INT:    return "0";
        case TY_FLOAT:  return "0.0";
        case TY_BOOL:   return "false";
        case TY_STRING: return "\"\"";
        case TY_LIST:   return "zg_list_new()";
        case TY_DICT:   return "zg_dict_new()";
        case TY_ANY:    return "zg_any_null()";
        default:        return "0";
    }
}

static void cg_gen_stmt_list(CodeGen* cg, ZgStmt* block) {
    if (!block) return;
    for (int i = 0; i < block->stmt_count; i++)
        cg_gen_stmt(cg, block->stmts[i]);
}

/* emit the zcatch body, including the optional error binding */
static void cg_gen_catch_body(CodeGen* cg, ZgStmt* stmt) {
    if (stmt->name) {
        ZgType* srt = (ZgType*)arena_alloc(cg->arena, sizeof(ZgType), 8);
        srt->kind = TY_STRING;
        sym_push_scope(&cg->symtab);
        cg_indent(cg);
        buf_printf(&cg->out, "char* %s = zg_errmsg;\n", stmt->name);
        sym_insert(&cg->symtab, stmt->name, SYM_VAR, srt);
        cg_gen_stmt_list(cg, stmt->else_block);
        sym_pop_scope(&cg->symtab);
    } else {
        cg_gen_stmt_list(cg, stmt->else_block);
    }
}

void cg_gen_stmt(CodeGen* cg, ZgStmt* stmt) {
    if (!stmt) return;

    switch (stmt->kind) {
        case STMT_VAR_DECL: {
            const char* cname = cg_type_name(stmt->type);
            cg_indent(cg);
            if (stmt->is_const)
                buf_puts(&cg->out, "const ");
            buf_printf(&cg->out, "%s %s", cname, stmt->name);
            /* 'x: T = Nil;' takes the default-init path: the null
               literal yields the empty/null value of the declared type */
            bool has_real_init = stmt->init &&
                                 stmt->init->kind != EXPR_NIL;
            if (has_real_init) {
                buf_puts(&cg->out, " = ");
                if (stmt->type && stmt->type->kind == TY_ANY)
                    cg_gen_box_any(cg, stmt->init);   /* box into ZgAny */
                else {
                    /* auto-unbox: 'n: int = things[0];' (init is any) */
                    ZgType* it = infer_type(cg, stmt->init);
                    if (it && it->kind == TY_ANY && stmt->type &&
                        stmt->type->kind != TY_ANY &&
                        stmt->type->kind != TY_VOID)
                        cg_gen_unbox_any(cg, stmt->init, stmt->type);
                    else
                        cg_gen_expr(cg, stmt->init);
                }
            } else if (is_2d(stmt->type)) {
                buf_puts(&cg->out, " = zg_i2d_new(4)");
            } else if (stmt->type && stmt->type->kind == TY_FIXED_ARRAY) {
                buf_printf(&cg->out, " = zg_int_arr_new(%lld)",
                           (long long)stmt->type->size);
            } else if (is_array_kind(stmt->type)) {
                buf_puts(&cg->out, " = zg_int_arr_new(0)");
            } else if (stmt->type && stmt->type->kind == TY_STRUCT) {
                buf_puts(&cg->out, " = {0}");
            } else {
                buf_printf(&cg->out, " = %s", cg_default_init(stmt->type));
            }
            buf_puts(&cg->out, ";\n");
            sym_insert(&cg->symtab, stmt->name, SYM_VAR, stmt->type);
            break;
        }

        case STMT_ASSIGN: {
            const char* op = stmt->name ? stmt->name : "=";
            ZgExpr* t = stmt->target;
            ZgExpr* v = stmt->value;
            cg_indent(cg);

            if (t && t->kind == EXPR_INDEX && v) {
                ZgExpr* base = t->left;

                /* m[i][j] = v  (2-D root) */
                if (base->kind == EXPR_INDEX && base->index != NULL &&
                    base->left && is_2d(infer_type(cg, base->left))) {
                    buf_puts(&cg->out, "zg_i2d_set(&");
                    cg_gen_expr(cg, base->left);
                    buf_puts(&cg->out, ", ");
                    cg_gen_expr(cg, base->index);
                    buf_puts(&cg->out, ", ");
                    cg_gen_expr(cg, t->index);
                    buf_puts(&cg->out, ", (int64_t)(");
                    cg_gen_expr(cg, v);
                    buf_puts(&cg->out, "));\n");
                    break;
                }

                ZgType* bt = infer_type(cg, base);

                /* dictionary: zg_dict_set(&d, key, boxed) */
                if (bt && bt->kind == TY_DICT) {
                    buf_puts(&cg->out, "zg_dict_set(&");
                    cg_gen_expr(cg, base);
                    buf_puts(&cg->out, ", ");
                    cg_gen_expr(cg, t->index);
                    buf_puts(&cg->out, ", ");
                    cg_gen_dict_value(cg, v, bt->second);
                    buf_puts(&cg->out, ");\n");
                    break;
                }

                /* int array: auto-growing indexed assignment */
                if (is_array_kind(bt)) {
                    buf_puts(&cg->out, "zg_iset(&");
                    cg_gen_expr(cg, base);
                    buf_puts(&cg->out, ", ");
                    cg_gen_expr(cg, t->index);
                    buf_puts(&cg->out, ", ");
                    if (strcmp(op, "=") == 0) {
                        buf_puts(&cg->out, "(int64_t)(");
                        cg_gen_expr(cg, v);
                        buf_puts(&cg->out, ")");
                    } else {
                        buf_printf(&cg->out, "((");
                        cg_gen_expr(cg, base);
                        buf_printf(&cg->out, ").data[");
                        cg_gen_expr(cg, t->index);
                        buf_printf(&cg->out, "]) %s (", op);
                        cg_gen_expr(cg, v);
                        buf_putc(&cg->out, ')');
                    }
                    buf_puts(&cg->out, ");\n");
                    break;
                }
            }

            /* checked compound division for simple targets:
               t /= v  →  t = zg_idiv(t, v)   (catchable) */
            if (v && (strcmp(op, "/=") == 0 || strcmp(op, "%=") == 0) &&
                t && (t->kind == EXPR_IDENT || t->kind == EXPR_MEMBER)) {
                ZgType* tt = infer_type(cg, t);
                ZgType* vt = infer_type(cg, v);
                if ((tt ? tt->kind : TY_INT) == TY_INT &&
                    (vt ? vt->kind : TY_INT) == TY_INT) {
                    cg_gen_expr(cg, t);
                    buf_puts(&cg->out, strcmp(op, "/=") == 0
                               ? " = zg_idiv(" : " = zg_imod(");
                    cg_gen_expr(cg, t);
                    buf_puts(&cg->out, ", ");
                    cg_gen_expr(cg, v);
                    buf_puts(&cg->out, ");\n");
                    break;
                }
            }

            /* generic assignment (ident, member, simple index) */
            if (t) cg_gen_expr(cg, t);
            buf_printf(&cg->out, " %s ", op);
            if (v) {
                /* plain assignment to an 'any' target boxes the value */
                if (strcmp(op, "=") == 0 && t) {
                    ZgType* tt = infer_type(cg, t);
                    if (tt && tt->kind == TY_ANY) {
                        cg_gen_box_any(cg, v);
                        buf_puts(&cg->out, ";\n");
                        break;
                    }
                }
                cg_gen_expr(cg, v);
            } else buf_putc(&cg->out, '0');
            buf_puts(&cg->out, ";\n");
            break;
        }

        case STMT_EXPR: {
            cg_indent(cg);
            if (stmt->expr) cg_gen_expr(cg, stmt->expr);
            buf_puts(&cg->out, ";\n");
            break;
        }

        case STMT_IF: {
            cg_indent(cg);
            buf_puts(&cg->out, "if (");
            cg_gen_cond(cg, stmt->cond);
            buf_puts(&cg->out, ") {\n");
            cg->indent++;
            cg_gen_stmt_list(cg, stmt->then_block);
            cg->indent--;
            cg_indent(cg);
            if (stmt->else_block) {
                if (stmt->else_block->kind == STMT_IF) {
                    buf_puts(&cg->out, "} else ");
                    cg_gen_stmt(cg, stmt->else_block);
                } else {
                    buf_puts(&cg->out, "} else {\n");
                    cg->indent++;
                    cg_gen_stmt_list(cg, stmt->else_block);
                    cg->indent--;
                    cg_indent(cg);
                    buf_puts(&cg->out, "}\n");
                }
            } else {
                buf_puts(&cg->out, "}\n");   /* close the if block */
            }
            break;
        }

        case STMT_WHILE: {
            cg_indent(cg);
            buf_puts(&cg->out, "while (");
            cg_gen_cond(cg, stmt->cond);
            buf_puts(&cg->out, ") {\n");
            cg->indent++;
            cg_gen_stmt_list(cg, stmt->then_block);
            cg->indent--;
            cg_indent(cg);
            buf_puts(&cg->out, "}\n");
            break;
        }

        case STMT_DO_WHILE: {
            cg_indent(cg);
            buf_puts(&cg->out, "do {\n");
            cg->indent++;
            cg_gen_stmt_list(cg, stmt->then_block);
            cg->indent--;
            cg_indent(cg);
            buf_puts(&cg->out, "} while (");
            cg_gen_cond(cg, stmt->cond);
            buf_puts(&cg->out, ");\n");
            break;
        }

        case STMT_TRY: {
            /* ztry [body] [zcatch [err] [handler]] [zfinally [cleanup]]
               → setjmp handler-stack pattern.
               The finally block runs on ALL paths: normal completion,
               after a caught error, and before an error propagates
               outward (including a throw from the catch body). */
            int z  = cg_new_label(cg);
            int z2 = cg_new_label(cg);
            bool has_catch   = (stmt->else_block != NULL);
            bool has_finally = (stmt->finally_block != NULL);

            cg_indent(cg);
            buf_puts(&cg->out, "{\n");
            cg->indent++;

            /* ── try phase ── */
            cg_indent(cg);
            buf_printf(&cg->out, "int _zr%d = setjmp(zg_handlers[zg_hdepth]);\n", z);
            cg_indent(cg);
            buf_printf(&cg->out, "if (_zr%d == 0) {\n", z);
            cg->indent++;
            buf_puts(&cg->out, "zg_hdepth++;\n");
            cg_gen_stmt_list(cg, stmt->then_block);
            buf_puts(&cg->out, "zg_hdepth--;\n");
            if (has_finally)
                cg_gen_stmt_list(cg, stmt->finally_block);  /* normal path */
            cg->indent--;

            cg_indent(cg);
            buf_puts(&cg->out, "} else {\n");
            cg->indent++;

            if (has_catch) {
                if (has_finally) {
                    /* Protect the catch phase with a re-armed handler so
                       a throw from the catch body still runs the finally
                       before propagating outward. */
                    cg_indent(cg);
                    buf_printf(&cg->out,
                               "int _zr%d = setjmp(zg_handlers[zg_hdepth]);\n", z2);
                    cg_indent(cg);
                    buf_printf(&cg->out, "if (_zr%d == 0) {\n", z2);
                    cg->indent++;
                    buf_puts(&cg->out, "zg_hdepth++;\n");
                    cg_gen_catch_body(cg, stmt);
                    buf_puts(&cg->out, "zg_hdepth--;\n");
                    cg->indent--;
                    cg_indent(cg);
                    buf_puts(&cg->out, "}\n");
                    cg_gen_stmt_list(cg, stmt->finally_block);
                    cg_indent(cg);
                    buf_printf(&cg->out, "if (_zr%d != 0) zg_rethrow();\n", z2);
                } else {
                    cg_gen_catch_body(cg, stmt);
                }
            } else {
                /* no catch: run finally, then propagate the error */
                if (has_finally)
                    cg_gen_stmt_list(cg, stmt->finally_block);
                cg_indent(cg);
                buf_puts(&cg->out, "zg_rethrow();\n");
            }

            cg->indent--;
            cg_indent(cg);
            buf_puts(&cg->out, "}\n");
            cg->indent--;
            cg_indent(cg);
            buf_puts(&cg->out, "}\n");
            break;
        }

        case STMT_LOOP_RANGE: {
            const char* vtype = stmt->loop_var_type &&
                                stmt->loop_var_type->kind != TY_VOID
                              ? cg_type_name(stmt->loop_var_type) : "int64_t";

            /* register the loop variables BEFORE the body is generated so
               inference inside the body sees their declared types */
            sym_insert(&cg->symtab, stmt->loop_var, SYM_VAR,
                       stmt->loop_var_type);
            if (stmt->loop_var2)
                sym_insert(&cg->symtab, stmt->loop_var2, SYM_VAR,
                           stmt->loop_var_type2);

            /* ── element iteration: loop x in array [ ... ] ──
               Single-bound form stores the collection in range_end;
               when it infers as a 1-D int array, iterate elements. */
            ZgType* bt = infer_type(cg, stmt->range_end);
            if (is_array_kind(bt) && !is_2d(bt)) {
                int il = cg_new_label(cg);
                cg_indent(cg);
                buf_printf(&cg->out,
                    "for (int64_t _i%d = 0; _i%d < (", il, il);
                cg_gen_expr(cg, stmt->range_end);
                buf_printf(&cg->out, ").len; _i%d++) {\n", il);
                cg->indent++;
                cg_indent(cg);
                buf_printf(&cg->out, "%s %s = ", vtype, stmt->loop_var);
                buf_printf(&cg->out, "(");
                cg_gen_expr(cg, stmt->range_end);
                buf_printf(&cg->out, ").data[_i%d];\n", il);
                cg_gen_stmt_list(cg, stmt->then_block);
                cg->indent--;
                cg_indent(cg);
                buf_puts(&cg->out, "}\n");
                break;
            }

            /* ── list iteration: loop x: T in list [ ... ] ──
               Each element arrives as a ZgAny (tag-aware) and is
               unboxed to the declared loop-variable type. */
            if (bt && bt->kind == TY_LIST) {
                int il  = cg_new_label(cg);
                int ie  = cg_new_label(cg);
                cg_indent(cg);
                buf_printf(&cg->out, "ZgList _lc%d = ", il);
                cg_gen_expr(cg, stmt->range_end);
                buf_printf(&cg->out, ";\n");
                cg_indent(cg);
                buf_printf(&cg->out,
                    "for (int64_t _i%d = 0; _i%d < _lc%d.len; _i%d++) {\n",
                    il, il, il, il);
                cg->indent++;
                cg_indent(cg);
                buf_printf(&cg->out, "ZgAny _e%d = zg_list_get(&_lc%d, _i%d);\n",
                           ie, il, il);
                cg_indent(cg);
                buf_printf(&cg->out, "%s %s = ", vtype, stmt->loop_var);
                ZgType* lvt = stmt->loop_var_type;
                if (lvt && lvt->kind == TY_FLOAT)
                    buf_printf(&cg->out, "zg_any_as_float(&_e%d);\n", ie);
                else if (lvt && lvt->kind == TY_STRING)
                    buf_printf(&cg->out, "zg_any_as_str(&_e%d);\n", ie);
                else if (lvt && lvt->kind == TY_BOOL)
                    buf_printf(&cg->out, "(zg_any_as_int(&_e%d) != 0);\n", ie);
                else if (lvt && lvt->kind == TY_ANY)
                    buf_printf(&cg->out, "_e%d;\n", ie);
                else /* int and fallback */
                    buf_printf(&cg->out, "zg_any_as_int(&_e%d);\n", ie);
                cg_gen_stmt_list(cg, stmt->then_block);
                cg->indent--;
                cg_indent(cg);
                buf_puts(&cg->out, "}\n");
                break;
            }

            /* ── dict iteration: loop k: string in dict [ ... ]
                              loop k: T, v: U in dict [ ... ] ──
               Single variable iterates KEYS; the two-variable form
               also unboxes each VALUE (stored tagged as ZgAny). */
            if (bt && bt->kind == TY_DICT) {
                int il = cg_new_label(cg);
                cg_indent(cg);
                buf_printf(&cg->out, "ZgDict _dc%d = ", il);
                cg_gen_expr(cg, stmt->range_end);
                buf_printf(&cg->out, ";\n");
                cg_indent(cg);
                buf_printf(&cg->out,
                    "for (int64_t _i%d = 0; _i%d < _dc%d.len; _i%d++) {\n",
                    il, il, il, il);
                cg->indent++;
                cg_indent(cg);
                if (stmt->loop_var_type &&
                    stmt->loop_var_type->kind == TY_ANY)
                    buf_printf(&cg->out,
                        "ZgAny %s = zg_any_str(_dc%d.keys[_i%d]);\n",
                        stmt->loop_var, il, il);
                else
                    buf_printf(&cg->out, "char* %s = _dc%d.keys[_i%d];\n",
                               stmt->loop_var, il, il);

                if (stmt->loop_var2) {
                    int ie = cg_new_label(cg);
                    char ev[32];
                    snprintf(ev, sizeof(ev), "_e%d", ie);
                    buf_printf(&cg->out,
                        "ZgAny _e%d = _dc%d.vals[_i%d] ? "
                        "*(ZgAny*)_dc%d.vals[_i%d] : zg_any_null();\n",
                        ie, il, il, il, il);
                    cg_gen_unbox_loop_var(cg, stmt->loop_var2, ev,
                                          stmt->loop_var_type2);
                }

                cg_gen_stmt_list(cg, stmt->then_block);
                cg->indent--;
                cg_indent(cg);
                buf_puts(&cg->out, "}\n");
                break;
            }

            /* ── dynamic bound: loop x in <any-expression> [ ... ] ──
               The collection is only known at runtime (e.g. reading a
               dict stored inside a list: mylist[index]) — dispatch on
               the any tag: 6=dict, 4=list, 5=int[]; else throw. */
            if (bt && bt->kind == TY_ANY) {
                int ia = cg_new_label(cg);
                cg_indent(cg);
                buf_printf(&cg->out, "ZgAny _an%d = ", ia);
                cg_gen_expr(cg, stmt->range_end);
                buf_puts(&cg->out, ";\n");

                if (stmt->loop_var2) {
                    /* key-value iteration: only dicts qualify */
                    cg_indent(cg);
                    buf_printf(&cg->out, "if (_an%d.tag == 6) {\n", ia);
                    cg->indent++;
                    cg_indent(cg);
                    buf_printf(&cg->out,
                        "ZgDict _dc%d = *(ZgDict*)_an%d.val;\n", ia, ia);
                    cg_indent(cg);
                    buf_printf(&cg->out,
                        "for (int64_t _i%d = 0; _i%d < _dc%d.len; _i%d++) {\n",
                        ia, ia, ia, ia);
                    cg->indent++;
                    cg_indent(cg);
                    if (stmt->loop_var_type &&
                        stmt->loop_var_type->kind == TY_ANY)
                        buf_printf(&cg->out,
                            "ZgAny %s = zg_any_str(_dc%d.keys[_i%d]);\n",
                            stmt->loop_var, ia, ia);
                    else
                        buf_printf(&cg->out, "char* %s = _dc%d.keys[_i%d];\n",
                                   stmt->loop_var, ia, ia);
                    int ie = cg_new_label(cg);
                    char ev[32];
                    snprintf(ev, sizeof(ev), "_e%d", ie);
                    buf_printf(&cg->out,
                        "ZgAny _e%d = _dc%d.vals[_i%d] ? "
                        "*(ZgAny*)_dc%d.vals[_i%d] : zg_any_null();\n",
                        ie, ia, ia, ia, ia);
                    cg_gen_unbox_loop_var(cg, stmt->loop_var2, ev,
                                          stmt->loop_var_type2);
                    cg_gen_stmt_list(cg, stmt->then_block);
                    cg->indent--;
                    cg_indent(cg);
                    buf_puts(&cg->out, "}\n");
                    cg->indent--;
                    cg_indent(cg);
                    buf_puts(&cg->out, "} else {\n");
                    cg->indent++;
                    buf_puts(&cg->out,
                        "zg_throw(\"cannot iterate this value as key-value\");\n");
                    cg->indent--;
                    cg_indent(cg);
                    buf_puts(&cg->out, "}\n");
                } else {
                    /* single variable: dict keys / list elements / array */
                    /* ── dict → keys ── */
                    cg_indent(cg);
                    buf_printf(&cg->out, "if (_an%d.tag == 6) {\n", ia);
                    cg->indent++;
                    cg_indent(cg);
                    buf_printf(&cg->out,
                        "ZgDict _dc%d = *(ZgDict*)_an%d.val;\n", ia, ia);
                    cg_indent(cg);
                    buf_printf(&cg->out,
                        "for (int64_t _i%d = 0; _i%d < _dc%d.len; _i%d++) {\n",
                        ia, ia, ia, ia);
                    cg->indent++;
                    int ik = cg_new_label(cg);
                    char ek[32];
                    snprintf(ek, sizeof(ek), "_ek%d", ik);
                    buf_printf(&cg->out,
                        "ZgAny %s = zg_any_str(_dc%d.keys[_i%d]);\n",
                        ek, ia, ia);
                    cg_gen_unbox_loop_var(cg, stmt->loop_var, ek,
                                          stmt->loop_var_type);
                    cg_gen_stmt_list(cg, stmt->then_block);
                    cg->indent--;
                    cg_indent(cg);
                    buf_puts(&cg->out, "}\n");
                    cg->indent--;

                    /* ── list → elements ── */
                    cg_indent(cg);
                    buf_printf(&cg->out, "} else if (_an%d.tag == 4) {\n", ia);
                    cg->indent++;
                    cg_indent(cg);
                    buf_printf(&cg->out,
                        "ZgList _lc%d = *(ZgList*)_an%d.val;\n", ia, ia);
                    cg_indent(cg);
                    buf_printf(&cg->out,
                        "for (int64_t _i%d = 0; _i%d < _lc%d.len; _i%d++) {\n",
                        ia, ia, ia, ia);
                    cg->indent++;
                    int il2 = cg_new_label(cg);
                    char el[32];
                    snprintf(el, sizeof(el), "_e%d", il2);
                    buf_printf(&cg->out,
                        "ZgAny %s = zg_list_get(&_lc%d, _i%d);\n",
                        el, ia, ia);
                    cg_gen_unbox_loop_var(cg, stmt->loop_var, el,
                                          stmt->loop_var_type);
                    cg_gen_stmt_list(cg, stmt->then_block);
                    cg->indent--;
                    cg_indent(cg);
                    buf_puts(&cg->out, "}\n");
                    cg->indent--;

                    /* ── int[] → elements ── */
                    cg_indent(cg);
                    buf_printf(&cg->out,
                        "} else if (_an%d.tag == 5) {\n", ia);
                    cg->indent++;
                    cg_indent(cg);
                    buf_printf(&cg->out,
                        "ZgIntArr _ar%d = *(ZgIntArr*)_an%d.val;\n", ia, ia);
                    cg_indent(cg);
                    buf_printf(&cg->out,
                        "for (int64_t _i%d = 0; _i%d < _ar%d.len; _i%d++) {\n",
                        ia, ia, ia, ia);
                    cg->indent++;
                    int ia2 = cg_new_label(cg);
                    char ea[32];
                    snprintf(ea, sizeof(ea), "_e%d", ia2);
                    buf_printf(&cg->out,
                        "ZgAny %s = zg_any_int(_ar%d.data[_i%d]);\n",
                        ea, ia, ia);
                    cg_gen_unbox_loop_var(cg, stmt->loop_var, ea,
                                          stmt->loop_var_type);
                    cg_gen_stmt_list(cg, stmt->then_block);
                    cg->indent--;
                    cg_indent(cg);
                    buf_puts(&cg->out, "}\n");
                    cg->indent--;

                    /* ── anything else: runtime error ── */
                    cg_indent(cg);
                    buf_puts(&cg->out, "} else {\n");
                    cg->indent++;
                    buf_puts(&cg->out,
                        "zg_throw(\"cannot iterate this value\");\n");
                    cg->indent--;
                    cg_indent(cg);
                    buf_puts(&cg->out, "}\n");
                }
                break;
            }

            /* ── numeric range: direction-aware (ascending/descending) ── */
            int e = cg_new_label(cg);
            int d = cg_new_label(cg);

            cg_indent(cg);
            buf_printf(&cg->out, "for (%s %s = ", vtype, stmt->loop_var);
            cg_gen_expr(cg, stmt->range_start);
            buf_printf(&cg->out, ", _e%d = (", e);
            cg_gen_expr(cg, stmt->range_end);
            buf_printf(&cg->out, "), _d%d = (_e%d > %s) ? 1 : -1; ", d, e, stmt->loop_var);
            buf_printf(&cg->out, "_d%d > 0 ? (%s < _e%d) : (%s > _e%d); ", d, stmt->loop_var, e, stmt->loop_var, e);
            buf_printf(&cg->out, "%s += _d%d) {\n", stmt->loop_var, d);

            cg->indent++;
            cg_gen_stmt_list(cg, stmt->then_block);
            cg->indent--;
            cg_indent(cg);
            buf_puts(&cg->out, "}\n");
            break;
        }

        case STMT_MATCH: {
            cg_indent(cg);
            buf_puts(&cg->out, "switch (");
            cg_gen_expr(cg, stmt->match_subject);
            buf_puts(&cg->out, ") {\n");
            for (int i = 0; i < stmt->match_case_count; i++) {
                cg_indent(cg);
                buf_puts(&cg->out, "case ");
                cg_gen_expr(cg, stmt->match_cases[i].pattern);
                buf_puts(&cg->out, ":\n");
                cg->indent++;
                if (stmt->match_cases[i].body)
                    cg_gen_stmt(cg, stmt->match_cases[i].body);
                cg_indent(cg);
                buf_puts(&cg->out, "break;\n");
                cg->indent--;
            }
            if (stmt->match_default) {
                cg_indent(cg);
                buf_puts(&cg->out, "default:\n");
                cg->indent++;
                cg_gen_stmt(cg, stmt->match_default);
                cg->indent--;
            }
            cg_indent(cg);
            buf_puts(&cg->out, "}\n");
            break;
        }

        case STMT_RETURN: {
            cg_indent(cg);
            buf_puts(&cg->out, "return");
            if (stmt->expr) {
                buf_puts(&cg->out, " ");
                if (cg->ret_is_any) cg_gen_box_any(cg, stmt->expr);
                else                cg_gen_expr(cg, stmt->expr);
            } else if (cg->ret_is_any) {
                buf_puts(&cg->out, " zg_any_null()");   /* bare return → null */
            }
            buf_puts(&cg->out, ";\n");
            break;
        }

        case STMT_BLOCK:
            cg_gen_stmt_list(cg, stmt);
            break;

        case STMT_IMPORT:
            break;   /* imports are resolved before codegen */

        case STMT_BREAK:
            cg_indent(cg);
            buf_puts(&cg->out, "break;\n");
            break;

        case STMT_CONTINUE:
            cg_indent(cg);
            buf_puts(&cg->out, "continue;\n");
            break;
    }
}

/* ── Function codegen ────────────────────────────────────────────── */

/* Emit a C prototype "static RET name(params);" — prototypes for ALL
   functions are emitted before any body, so call order is free
   (forward calls, recursion, and imported functions appended last). */
static void cg_emit_prototype(CodeGen* cg, ZgFunc* fn) {
    bool is_main = (strcmp(fn->name, "main") == 0);
    char fname_buf[256];
    if (is_main) snprintf(fname_buf, sizeof(fname_buf), "zg_main");
    else         snprintf(fname_buf, sizeof(fname_buf), "zgfn_%s", fn->name);

    ZgType* ret = fn->return_type;
    cg_indent(cg);
    buf_puts(&cg->out, "static ");
    buf_printf(&cg->out, "%s %s(", ret ? cg_type_name(ret) : "void",
               fname_buf);
    bool first = true;
    for (int i = 0; i < fn->param_count; i++) {
        if (strcmp(fn->params[i].name, "this") == 0) continue;
        if (!first) buf_puts(&cg->out, ", ");
        first = false;
        buf_printf(&cg->out, "%s %s",
                   cg_type_name(fn->params[i].type), fn->params[i].name);
    }
    buf_puts(&cg->out, ");\n");
}

void cg_gen_func(CodeGen* cg, ZgFunc* fn) {
    bool is_main = (strcmp(fn->name, "main") == 0);
    char fname_buf[256];
    const char* fname;
    if (is_main) {
        fname = "zg_main";
    } else {
        snprintf(fname_buf, sizeof(fname_buf), "zgfn_%s", fn->name);
        fname = fname_buf;
    }
    ZgType* ret = fn->return_type;

    cg->ret_is_any = (ret && ret->kind == TY_ANY);

    cg_indent(cg);
    buf_puts(&cg->out, "static ");
    buf_printf(&cg->out, "%s %s(", ret ? cg_type_name(ret) : "void", fname);

    sym_push_scope(&cg->symtab);
    bool first = true;
    for (int i = 0; i < fn->param_count; i++) {
        if (strcmp(fn->params[i].name, "this") == 0) continue;
        if (!first) buf_puts(&cg->out, ", ");
        first = false;
        buf_printf(&cg->out, "%s %s",
                   cg_type_name(fn->params[i].type), fn->params[i].name);
        sym_insert(&cg->symtab, fn->params[i].name, SYM_PARAM, fn->params[i].type);
    }
    buf_puts(&cg->out, ") {\n");

    cg->indent++;
    cg->current_func = fname;
    cg_gen_stmt_list(cg, fn->body);
    cg->indent--;
    cg->current_func = NULL;
    cg->ret_is_any = false;

    cg_indent(cg);
    buf_puts(&cg->out, "}\n\n");
    sym_pop_scope(&cg->symtab);
}

/* ── Struct codegen ──────────────────────────────────────────────── */

static void cg_gen_method(CodeGen* cg, ZgStruct* s, ZgFunc* fn, bool is_init) {
    const char* mname = is_init ? "new" : fn->name;
    ZgType* ret = is_init ? NULL : fn->return_type;

    cg_indent(cg);
    buf_puts(&cg->out, "static ");
    if (is_init) buf_printf(&cg->out, "%s ", s->name);        /* returns S */
    else         buf_printf(&cg->out, "%s ", ret ? cg_type_name(ret) : "void");
    buf_printf(&cg->out, "%s_%s(", s->name, mname);

    cg->self_is_ptr = !is_init;
    cg->current_struct = s;
    cg->ret_is_any = (!is_init && ret && ret->kind == TY_ANY);
    sym_push_scope(&cg->symtab);

    bool first = true;
    bool has_this = false;
    for (int i = 0; i < fn->param_count; i++) {
        const char* pn = fn->params[i].name;
        if (strcmp(pn, "this") == 0) {
            has_this = true;
            if (is_init) continue;          /* _init: self is a local value  */
            if (!first) buf_puts(&cg->out, ", ");
            buf_printf(&cg->out, "%s* self", s->name);
            first = false;
            continue;
        }
        if (!first) buf_puts(&cg->out, ", ");
        first = false;
        buf_printf(&cg->out, "%s %s", cg_type_name(fn->params[i].type), pn);
        sym_insert(&cg->symtab, pn, SYM_PARAM, fn->params[i].type);
    }
    if (!has_this && !is_init) {
        /* method without explicit this — still receive self */
        if (!first) buf_puts(&cg->out, ", ");
        buf_printf(&cg->out, "%s* self", s->name);
    }
    buf_puts(&cg->out, ") {\n");

    cg->indent++;
    if (is_init)
        buf_printf(&cg->out, "%s self = {0};\n", s->name);
    cg_gen_stmt_list(cg, fn->body);
    if (is_init)
        buf_puts(&cg->out, "    return self;\n");
    cg->indent--;

    cg_indent(cg);
    buf_puts(&cg->out, "}\n\n");

    sym_pop_scope(&cg->symtab);
    cg->current_struct = NULL;
    cg->self_is_ptr = true;
    cg->ret_is_any = false;
}

void cg_gen_struct(CodeGen* cg, ZgStruct* s) {
    /* C typedef */
    buf_printf(&cg->out, "typedef struct %s {\n", s->name);
    cg->indent++;
    for (int i = 0; i < s->field_count; i++) {
        cg_indent(cg);
        buf_printf(&cg->out, "%s %s;\n",
                   cg_type_name(s->fields[i].type), s->fields[i].name);
    }
    cg->indent--;
    buf_printf(&cg->out, "} %s;\n\n", s->name);

    /* method prototypes — bodies may call each other in any order */
    for (int i = 0; i < s->method_count; i++) {
        ZgFunc* m  = s->methods[i];
        bool   ini = (strcmp(m->name, "_init") == 0);
        cg_indent(cg);
        buf_puts(&cg->out, "static ");
        if (ini) buf_printf(&cg->out, "%s ", s->name);
        else buf_printf(&cg->out, "%s ",
                        m->return_type ? cg_type_name(m->return_type)
                                       : "void");
        buf_printf(&cg->out, "%s_%s(", s->name, ini ? "new" : m->name);
        bool first = true;
        if (!ini) {
            buf_printf(&cg->out, "%s* self", s->name);
            first = false;
        }
        for (int j = 0; j < m->param_count; j++) {
            if (strcmp(m->params[j].name, "this") == 0) continue;
            if (!first) buf_puts(&cg->out, ", ");
            first = false;
            buf_printf(&cg->out, "%s %s",
                       cg_type_name(m->params[j].type), m->params[j].name);
        }
        buf_puts(&cg->out, ");\n");
    }
    if (s->method_count > 0) buf_putc(&cg->out, '\n');

    /* constructor first, then methods */
    for (int i = 0; i < s->method_count; i++)
        if (strcmp(s->methods[i]->name, "_init") == 0)
            cg_gen_method(cg, s, s->methods[i], true);

    for (int i = 0; i < s->method_count; i++)
        if (strcmp(s->methods[i]->name, "_init") != 0)
            cg_gen_method(cg, s, s->methods[i], false);
}

/* ── Top-level assembly ──────────────────────────────────────────── */

static bool is_main_guard(ZgStmt* s) {
    return s && s->kind == STMT_IF && s->cond &&
           s->cond->kind == EXPR_BINARY &&
           strcmp(s->cond->op, "==") == 0 &&
           s->cond->left && s->cond->left->kind == EXPR_IDENT &&
           strcmp(s->cond->left->name, "_name") == 0 &&
           s->cond->right && s->cond->right->kind == EXPR_STRING_LIT &&
           strcmp(s->cond->right->str_val, "_main") == 0;
}

void codegen_init(CodeGen* cg, Arena* arena,
                  const char* source, const char* filename) {
    buf_init(&cg->out);
    cg->arena = arena;
    cg->indent = 1;
    cg->temp_count = 0;
    cg->label_count = 0;
    cg->current_func = NULL;
    cg->current_struct = NULL;
    cg->self_is_ptr = true;
    cg->in_struct_method = false;
    cg->ret_is_any = false;
    cg->filename = filename;
    cg->errors = 0;
    srcdiag_init(&cg->diag, source, arena);
    sym_init(&cg->symtab, arena);
    sym_push_scope(&cg->symtab);
}

char* codegen_program(CodeGen* cg, ZgProgram* prog) {
    buf_puts(&cg->out, CG_HEADER);

    /* First pass: register structs and functions (+ duplicate diagnostics) */
    bool has_zg_main = false;
    for (int i = 0; i < prog->decl_count; i++) {
        ZgDecl* d = prog->decls[i];
        if (d->kind == DECL_STRUCT) {
            ZgSymbol* ex = sym_lookup(&cg->symtab, d->strct->name);
            if (ex && ex->kind == SYM_STRUCT) {
                char msg[256];
                snprintf(msg, sizeof(msg),
                         "duplicate struct name '%s' — already defined "
                         "(locally or by an import); the first definition "
                         "is shown below", d->strct->name);
                cg->errors++;
                srcdiag_report(&cg->diag, "error", cg->filename,
                               ex->loc.line, ex->loc.col,
                               msg, NULL, 0);
            }
            sym_insert_struct(&cg->symtab, d->strct);
        } else if (d->kind == DECL_FUNC) {
            ZgSymbol* ex = sym_lookup(&cg->symtab, d->func->name);
            if (ex && ex->kind == SYM_FUNC) {
                char msg[256];
                snprintf(msg, sizeof(msg),
                         "duplicate function '%s' — already defined "
                         "(locally or by an import); the first definition "
                         "is shown below", d->func->name);
                cg->errors++;
                srcdiag_report(&cg->diag, "error", cg->filename,
                               ex->loc.line, ex->loc.col,
                               msg, NULL, 0);
            }
            sym_insert_func(&cg->symtab, d->func);
            if (strcmp(d->func->name, "main") == 0) has_zg_main = true;
        }
    }

    /* Prototypes pass: every function declared before any body, so call
       order is free (forward calls, recursion, imported functions) */
    for (int i = 0; i < prog->decl_count; i++)
        if (prog->decls[i]->kind == DECL_FUNC)
            cg_emit_prototype(cg, prog->decls[i]->func);
    buf_putc(&cg->out, '\n');

    /* Second pass: structs, then function bodies */
    for (int i = 0; i < prog->decl_count; i++) {
        ZgDecl* d = prog->decls[i];
        if (d->kind == DECL_STRUCT) cg_gen_struct(cg, d->strct);
    }
    for (int i = 0; i < prog->decl_count; i++) {
        ZgDecl* d = prog->decls[i];
        if (d->kind == DECL_FUNC) cg_gen_func(cg, d->func);
    }

    /* Collect top-level statements; extract the _name == "_main" guard */
    ZgStmt* tops[512];
    int ntop = 0;
    ZgStmt* guard_body = NULL;
    for (int i = 0; i < prog->decl_count; i++) {
        ZgDecl* d = prog->decls[i];
        if (d->kind != DECL_STMT || !d->stmt) continue;
        if (is_main_guard(d->stmt))
            guard_body = d->stmt->then_block;
        else if (ntop < 512)
            tops[ntop++] = d->stmt;
    }

    /* warning: a program with no entry point produces an empty main */
    if (ntop == 0 && !guard_body && !has_zg_main)
        srcdiag_report(&cg->diag, "warning", cg->filename, 0, 0,
                       "program has no entry point — no top-level code, "
                       "no \"_main\" guard, and no fn main; the program "
                       "will do nothing when run",
                       NULL, 0);

    /* Synthesize C main() from top-level code */
    cg->indent = 1;
    buf_puts(&cg->out, "int main() {\n");
    cg->indent++;
    for (int i = 0; i < ntop; i++)
        cg_gen_stmt(cg, tops[i]);
    if (guard_body)
        cg_gen_stmt_list(cg, guard_body);
    else if (ntop == 0 && has_zg_main)
        buf_puts(&cg->out, "    zg_main();\n");
    buf_puts(&cg->out, "    return 0;\n");
    cg->indent--;
    buf_puts(&cg->out, "}\n");

    return buf_release(&cg->out);
}