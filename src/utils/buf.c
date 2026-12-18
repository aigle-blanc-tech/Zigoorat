#include "buf.h"
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>

#define BUF_INIT_CAP 4096

void buf_init(Buf* b) {
    b->cap  = BUF_INIT_CAP;
    b->len  = 0;
    b->data = (char*)malloc(b->cap);
    b->data[0] = '\0';
}

void buf_free(Buf* b) {
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

static void buf_grow(Buf* b, size_t need) {
    if (b->len + need <= b->cap) return;
    while (b->cap < b->len + need)
        b->cap *= 2;
    b->data = (char*)realloc(b->data, b->cap);
}

void buf_putc(Buf* b, char c) {
    buf_grow(b, 1);
    b->data[b->len++] = c;
    b->data[b->len]   = '\0';
}

void buf_puts(Buf* b, const char* s) {
    size_t sl = strlen(s);
    buf_grow(b, sl);
    memcpy(b->data + b->len, s, sl);
    b->len += sl;
    b->data[b->len] = '\0';
}

void buf_printf(Buf* b, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    buf_grow(b, (size_t)n + 1);
    va_start(ap, fmt);
    vsnprintf(b->data + b->len, (size_t)n + 1, fmt, ap);
    va_end(ap);
    b->len += (size_t)n;
}

void buf_indent(Buf* b, int level) {
    for (int i = 0; i < level; i++)
        buf_puts(b, "    ");
}

char* buf_release(Buf* b) {
    char* r = b->data;
    b->data = NULL;
    b->len = b->cap = 0;
    return r;
}