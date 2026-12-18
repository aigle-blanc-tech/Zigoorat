#ifndef ZG_SRCDIAG_H
#define ZG_SRCDIAG_H

#include "utils/arena.h"

/* Source-line table + diagnostic printer.
 *
 * When the compiler reads a file, the source text is kept; on the first
 * diagnostic the full file is split into lines (stored in the arena, so
 * there is nothing to free per-error). Every error/warning is then shown
 * with the offending source line and a caret under the exact column:
 *
 *   error[file.zg:12:1]: unexpected token '\'
 *      12 | \["while index < len(mylist)[
 *         | ^
 */

typedef struct {
    const char* src;      /* full source text (owned by caller)   */
    Arena*      arena;    /* line strings are allocated from here */
    char**      lines;    /* 1-based: lines[1..count]; NULL until built */
    int         count;
    int         built;
} SrcLines;

void srcdiag_init(SrcLines* sl, const char* src, Arena* arena);

/* kind: "error" or "warning" (warnings increment zg_warnings and never
 * fail the build). token/token_len underline a span; NULL/0 → one caret.
 * line < 1 → header only. */
void srcdiag_report(SrcLines* sl, const char* kind, const char* file,
                    int line, int col, const char* msg,
                    const char* token, int token_len);

extern int zg_warnings;   /* warnings printed so far */

#endif /* ZG_SRCDIAG_H */