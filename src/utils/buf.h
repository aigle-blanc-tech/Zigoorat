#ifndef ZG_BUF_H
#define ZG_BUF_H

#include <stddef.h>

/* Dynamic string buffer for code generation output. */

typedef struct {
    char*  data;
    size_t len;
    size_t cap;
} Buf;

void  buf_init(Buf* b);
void  buf_free(Buf* b);
void  buf_putc(Buf* b, char c);
void  buf_puts(Buf* b, const char* s);
void  buf_printf(Buf* b, const char* fmt, ...);
void  buf_indent(Buf* b, int level);
char* buf_release(Buf* b);  /* caller owns returned string */

#endif /* ZG_BUF_H */