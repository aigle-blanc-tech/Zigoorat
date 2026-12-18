#ifndef ZG_PARSER_H
#define ZG_PARSER_H

#include "ast.h"
#include "lexer.h"

/* Parser state */
typedef struct {
    Lexer  lexer;
    Token  current;
    Token  peek;
    Arena* arena;
    const char* filename;
    int    error_count;
    int    suppress;    /* when >0: errors are silent (speculative parsing) */
    int    no_index;    /* when >0: '[' after expr starts a block, never an index */
} Parser;

/* Public API */
void       parser_init(Parser* p, const char* source, const char* filename, Arena* arena);
ZgProgram* parser_parse_program(Parser* p);
ZgExpr*    parser_parse_expression(Parser* p);  /* parse one expression (public) */

/* Error reporting */
void parser_error(Parser* p, const char* fmt, ...);

#endif /* ZG_PARSER_H */