#ifndef ZG_LEXER_H
#define ZG_LEXER_H

#include "utils/arena.h"
#include "utils/srcdiag.h"
#include "compiler/ast.h"
#include <stdint.h>
#include <stdbool.h>

/* ── Token Types ─────────────────────────────────────────────────── */

typedef enum {
    /* literals */
    TK_INT,
    TK_FLOAT,
    TK_STRING,
    TK_INTERP_STRING,   /* zi"..." */

    /* identifiers */
    TK_IDENT,

    /* keywords */
    TK_FN,
    TK_INT_KW,
    TK_FLOAT_KW,
    TK_STRING_KW,
    TK_BOOL_KW,
    TK_VOID,
    TK_IF,
    TK_ELIF,
    TK_ELSE,
    TK_WHILE,
    TK_LOOP,
    TK_IN,
    TK_MATCH,
    TK_DEFAULT,
    TK_STRUCT,
    TK_TRUE,
    TK_FALSE,
    TK_RETURN,
    TK_THIS,
    TK_SET,
    TK_LIST,
    TK_AND,
    TK_OR,
    TK_NOT,
    TK_ZIG,
    TK_IMPORT,
    TK_BREAK,
    TK_CONTINUE,

    /* operators */
    TK_PLUS,
    TK_MINUS,
    TK_STAR,
    TK_SLASH,
    TK_PERCENT,
    TK_ASSIGN,
    TK_EQ,
    TK_NEQ,
    TK_LT,
    TK_GT,
    TK_LE,
    TK_GE,
    TK_PLUS_ASSIGN,
    TK_MINUS_ASSIGN,
    TK_STAR_ASSIGN,
    TK_SLASH_ASSIGN,
    TK_ARROW,        /* -> */
    TK_FAT_ARROW,    /* => */
    TK_COLON,
    TK_PIPE,         /* |  (union type / bitwise or) */

    /* delimiters */
    TK_LPAR,
    TK_RPAR,
    TK_LBRACKET,
    TK_RBRACKET,
    TK_LBRACE,
    TK_RBRACE,
    TK_SEMI,
    TK_COMMA,
    TK_DOT,

    /* extended operators */
    TK_INC,          /* ++ */
    TK_DEC,          /* -- */
    TK_SHL,          /* << */
    TK_SHR,          /* >> */
    TK_AMP,          /* &  */
    TK_CARET,        /* ^  */
    TK_TILDE,        /* ~  */
    TK_QUESTION,     /* ?  (ternary) */
    TK_AMP_ASSIGN,   /* &= */
    TK_CARET_ASSIGN, /* ^= */
    TK_PIPE_ASSIGN,  /* |= */
    TK_SHL_ASSIGN,   /* <<= */
    TK_SHR_ASSIGN,   /* >>= */

    /* extended keywords */
    TK_CONST,
    TK_AS,
    TK_DO,
    TK_ZTRY,           /* ztry  */
    TK_ZCATCH,         /* zcatch */
    TK_ZFINALLY,       /* zfinally */
    TK_NIL,            /* Nil — null literal */

    /* special */
    TK_EOF,
    TK_ERROR
} TokenKind;

typedef struct {
    TokenKind kind;
    SrcLoc    loc;
    /* lexeme data */
    int64_t   int_val;
    double    float_val;
    char*     str_val;     /* for strings, idents */
    char      text[16];    /* short operator text */
} Token;

/* ── Lexer API ───────────────────────────────────────────────────── */

typedef struct {
    const char* src;
    size_t      pos;
    size_t      len;
    int         line;
    int         col;
    const char* filename;
    Arena*      arena;

    Token       prev;
    Token       current;
    bool        has_more;
    int         lex_errors;   /* e.g. unterminated comments */
    SrcLines    diag;         /* stored source lines for diagnostics */
} Lexer;

void lexer_init(Lexer* lx, const char* source, const char* filename, Arena* arena);
Token lexer_next(Lexer* lx);
Token lexer_peek(Lexer* lx);

#endif /* ZG_LEXER_H */