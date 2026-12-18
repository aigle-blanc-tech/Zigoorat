#include "srcdiag.h"
#include <stdio.h>
#include <string.h>

int zg_warnings = 0;

void srcdiag_init(SrcLines* sl, const char* src, Arena* arena) {
    sl->src   = src;
    sl->arena = arena;
    sl->lines = NULL;
    sl->count = 0;
    sl->built = 0;
}

/* Split the source into lines (arena-backed, built once on first use). */
static void srcdiag_build(SrcLines* sl) {
    if (sl->built || !sl->src) return;

    int n = 1;
    for (const char* s = sl->src; *s; s++)
        if (*s == '\n') n++;

    sl->count = n;
    sl->lines = (char**)arena_alloc(sl->arena,
                    sizeof(char*) * (size_t)(n + 2), 8);
    memset(sl->lines, 0, sizeof(char*) * (size_t)(n + 2));

    const char* start = sl->src;
    for (int i = 1; i <= n; i++) {
        const char* nl = start;
        while (*nl && *nl != '\n') nl++;
        size_t len = (size_t)(nl - start);
        char* line = (char*)arena_alloc(sl->arena, len + 1, 1);
        memcpy(line, start, len);
        line[len] = '\0';
        if (len > 0 && line[len - 1] == '\r')   /* CRLF files */
            line[len - 1] = '\0';
        sl->lines[i] = line;
        start = (*nl == '\n') ? nl + 1 : nl;
    }
    sl->built = 1;
}

static int num_width(int n) {
    int w = 0;
    if (n <= 0) return 1;
    while (n) { w++; n /= 10; }
    return w;
}

void srcdiag_report(SrcLines* sl, const char* kind, const char* file,
                    int line, int col, const char* msg,
                    const char* token, int token_len) {
    (void)token;   /* span length is used; the text itself is not */
    if (strcmp(kind, "warning") == 0) zg_warnings++;

    if (line >= 1)
        fprintf(stderr, "%s[%s:%d:%d]: %s\n", kind, file, line, col, msg);
    else
        fprintf(stderr, "%s[%s]: %s\n", kind, file, msg);

    if (!sl || line < 1 || !sl->src) return;
    srcdiag_build(sl);
    if (line > sl->count) return;

    const char* src_line = sl->lines[line];
    if (!src_line) return;

    int w = num_width(line);
    fprintf(stderr, "%*d | %s\n", w, line, src_line);

    /* caret underline */
    size_t llen = strlen(src_line);
    int c = (col < 1) ? 1 : col;
    if (c > (int)llen + 1) c = (int)llen + 1;      /* clamp to line end */
    int span = (token_len > 0) ? token_len : 1;
    int avail = (int)llen - c + 1;
    if (avail < 1) avail = 1;
    if (span > avail) span = avail;

    fprintf(stderr, "%*s | %*s", w, "", w, "");
    for (int i = 1; i < c; i++) fputc(' ', stderr);
    for (int i = 0; i < span; i++) fputc('^', stderr);
    fputc('\n', stderr);
}