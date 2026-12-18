#include "lexer.h"
#include "ast.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <stdio.h>
#include <stdbool.h>

/* ── Keyword Table ───────────────────────────────────────────────── */

typedef struct {
    const char* word;
    TokenKind   kind;
} Keyword;

static const Keyword keywords[] = {
    {"fn",       TK_FN},
    {"int",      TK_INT_KW},
    {"float",    TK_FLOAT_KW},
    {"string",   TK_STRING_KW},
    {"bool",     TK_BOOL_KW},
    {"void",     TK_VOID},
    {"if",       TK_IF},
    {"elif",     TK_ELIF},
    {"else",     TK_ELSE},
    {"while",    TK_WHILE},
    {"loop",     TK_LOOP},
    {"in",       TK_IN},
    {"match",    TK_MATCH},
    {"default",  TK_DEFAULT},
    {"struct",   TK_STRUCT},
    {"true",     TK_TRUE},
    {"false",    TK_FALSE},
    {"return",   TK_RETURN},
    {"this",     TK_THIS},
    {"set",      TK_SET},
    {"list",     TK_LIST},
    {"and",      TK_AND},
    {"or",       TK_OR},
    {"not",      TK_NOT},
    {"zig",      TK_ZIG},
    {"import",   TK_IMPORT},
    {"break",    TK_BREAK},
    {"continue", TK_CONTINUE},
    {"const",    TK_CONST},
    {"as",       TK_AS},
    {"do",       TK_DO},
    {"ztry",     TK_ZTRY},
    {"zcatch",   TK_ZCATCH},
    {"zfinally", TK_ZFINALLY},
    {"Nil",      TK_NIL},
    {NULL, TK_EOF}
};

static TokenKind lookup_keyword(const char* word, size_t len) {
    for (int i = 0; keywords[i].word; i++) {
        if (strlen(keywords[i].word) == len &&
            strncmp(keywords[i].word, word, len) == 0)
            return keywords[i].kind;
    }
    return TK_IDENT;
}

/* ── Lexer initialization ────────────────────────────────────────── */

void lexer_init(Lexer* lx, const char* source, const char* filename, Arena* arena) {
    lx->src      = source;
    lx->pos      = 0;
    lx->len      = strlen(source);
    lx->line     = 1;
    lx->col      = 1;
    lx->filename = filename;
    lx->arena    = arena;
    lx->has_more = true;
    lx->lex_errors = 0;
    srcdiag_init(&lx->diag, source, arena);
    memset(&lx->prev, 0, sizeof(Token));
    memset(&lx->current, 0, sizeof(Token));
}

/* ── Helper: advance / peek ──────────────────────────────────────── */

static char lexer_peek_char(Lexer* lx) {
    return (lx->pos < lx->len) ? lx->src[lx->pos] : '\0';
}

static char lexer_peek_next(Lexer* lx) {
    return (lx->pos + 1 < lx->len) ? lx->src[lx->pos + 1] : '\0';
}

static char lexer_advance(Lexer* lx) {
    char c = lx->src[lx->pos++];
    if (c == '\n') { lx->line++; lx->col = 1; }
    else           { lx->col++; }
    return c;
}

/* Decide whether a '[' at lx->pos opens a [" ... "] comment or is the
   start of a string index like d["key"].
   Rules:
     1. Start of a line (only spaces/tabs before) → ALWAYS a comment,
        even directly after a ']' or ';' line.
     2. Mid-line: an expression terminator before (identifier, ')', ']',
        quote) → string index; otherwise → comment. */
static bool lexer_bracket_is_comment(Lexer* lx) {
    /* rule 1: start-of-line check (spaces/tabs only, NOT newlines) */
    size_t p = lx->pos;
    while (p > 0 && (lx->src[p - 1] == ' ' || lx->src[p - 1] == '\t'))
        p--;
    if (p == 0 || lx->src[p - 1] == '\n' || lx->src[p - 1] == '\r')
        return true;

    /* rule 2: mid-line — what precedes (skipping whitespace) */
    size_t back = lx->pos;
    while (back > 0) {
        char pc = lx->src[back - 1];
        if (pc == ' ' || pc == '\t' || pc == '\r' || pc == '\n') { back--; continue; }
        break;
    }
    if (back == 0) return true;                 /* start of file → comment */
    char ch = lx->src[back - 1];
    if (isalnum((unsigned char)ch) || ch == '_' || ch == ')' || ch == ']' ||
        ch == '"' || ch == '\'')
        return false;                           /* follows an expression → index */
    return true;                                /* standalone → comment */
}

static void lexer_skip_whitespace(Lexer* lx) {
    while (lx->pos < lx->len) {
        char c = lx->src[lx->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            lexer_advance(lx);
        } else if (c == '/' && lexer_peek_next(lx) == '/') {
            /* single-line comment */
            while (lx->pos < lx->len && lx->src[lx->pos] != '\n')
                lexer_advance(lx);
        } else if (c == '[' && lexer_peek_next(lx) == '"' &&
                   lexer_bracket_is_comment(lx)) {
            /* multi-line comment: [" ... "] — ends at the FIRST '"]' */
            int cl = lx->line, cc = lx->col;
            lexer_advance(lx); /* [ */
            lexer_advance(lx); /* " */
            bool closed = false;
            while (lx->pos < lx->len) {
                if (lx->src[lx->pos] == '"' &&
                    lx->pos + 1 < lx->len &&
                    lx->src[lx->pos + 1] == ']') {
                    lexer_advance(lx); /* " */
                    lexer_advance(lx); /* ] */
                    closed = true;
                    break;
                }
                lexer_advance(lx);
            }
            if (!closed) {
                lx->lex_errors++;
                srcdiag_report(&lx->diag, "error", lx->filename, cl, cc,
                               "unterminated multi-line comment "
                               "(expected [\" ... \"])",
                               "[", 2);
            }
        } else {
            break;
        }
    }
}

/* ── Lex a number ────────────────────────────────────────────────── */

static Token lex_number(Lexer* lx) {
    Token tk = {0};
    tk.loc = (SrcLoc){lx->line, lx->col, lx->filename};

    int64_t ival = 0;
    double  fval = 0.0;
    int     is_float = 0;

    while (isdigit((unsigned char)lexer_peek_char(lx)))
        ival = ival * 10 + (lexer_advance(lx) - '0');

    if (lexer_peek_char(lx) == '.' && isdigit((unsigned char)lexer_peek_next(lx))) {
        is_float = 1;
        fval = (double)ival;
        lexer_advance(lx); /* . */
        double frac = 0.1;
        while (isdigit((unsigned char)lexer_peek_char(lx))) {
            fval += (lexer_advance(lx) - '0') * frac;
            frac *= 0.1;
        }
    }

    if (is_float) {
        tk.kind = TK_FLOAT;
        tk.float_val = fval;
    } else {
        tk.kind = TK_INT;
        tk.int_val = ival;
    }
    return tk;
}

/* ── Lex a string literal ────────────────────────────────────────── */

static Token lex_string(Lexer* lx, char quote) {
    Token tk = {0};
    tk.loc = (SrcLoc){lx->line, lx->col, lx->filename};
    tk.kind = TK_STRING;

    lexer_advance(lx); /* opening quote */
    Arena* a = lx->arena;
    size_t cap = 256, len = 0;
    char* buf = (char*)arena_alloc(a, cap, 1);

    while (lx->pos < lx->len && lexer_peek_char(lx) != quote) {
        char c = lexer_advance(lx);
        if (c == '\\' && lx->pos < lx->len) {
            c = lexer_advance(lx);
            switch (c) {
                case 'n':  c = '\n'; break;
                case 't':  c = '\t'; break;
                case '\\': c = '\\'; break;
                case '"':  c = '"';  break;
                case '\'': c = '\''; break;
                default: break;
            }
        }
        if (len + 1 >= cap) {
            size_t new_cap = cap * 2;
            char* new_buf = (char*)arena_alloc(a, new_cap, 1);
            memcpy(new_buf, buf, len);
            buf = new_buf;
            cap = new_cap;
        }
        buf[len++] = c;
    }
    buf[len] = '\0';
    tk.str_val = buf;

    if (lexer_peek_char(lx) == quote)
        lexer_advance(lx); /* closing quote */

    return tk;
}

/* ── Lex an interpolated string: zi"..." ─────────────────────────── */

static Token lex_interp_string(Lexer* lx) {
    Token tk = {0};
    tk.loc = (SrcLoc){lx->line, lx->col, lx->filename};
    tk.kind = TK_INTERP_STRING;

    lexer_advance(lx); /* z */
    lexer_advance(lx); /* i */
    lexer_advance(lx); /* " */

    Arena* a = lx->arena;
    size_t cap = 256, len = 0;
    char* buf = (char*)arena_alloc(a, cap, 1);

    while (lx->pos < lx->len && lexer_peek_char(lx) != '"') {
        char c = lexer_advance(lx);
        if (c == '\\' && lx->pos < lx->len) {
            c = lexer_advance(lx);
            switch (c) {
                case 'n':  c = '\n'; break;
                case 't':  c = '\t'; break;
                case '{':  c = '{';  break;
                case '}':  c = '}';  break;
                default: break;
            }
        }
        if (len + 1 >= cap) {
            size_t new_cap = cap * 2;
            char* new_buf = (char*)arena_alloc(a, new_cap, 1);
            memcpy(new_buf, buf, len);
            buf = new_buf;
            cap = new_cap;
        }
        buf[len++] = c;
    }
    buf[len] = '\0';
    tk.str_val = buf;

    if (lexer_peek_char(lx) == '"')
        lexer_advance(lx); /* closing " */

    return tk;
}

/* ── Lex an identifier or keyword ────────────────────────────────── */

static Token lex_ident(Lexer* lx) {
    Token tk = {0};
    tk.loc = (SrcLoc){lx->line, lx->col, lx->filename};

    size_t start = lx->pos;
    while (isalnum((unsigned char)lexer_peek_char(lx)) ||
           lexer_peek_char(lx) == '_')
        lexer_advance(lx);

    size_t len = lx->pos - start;
    char* word = (char*)arena_alloc(lx->arena, len + 1, 1);
    memcpy(word, lx->src + start, len);
    word[len] = '\0';

    tk.kind = lookup_keyword(word, len);
    tk.str_val = word;
    return tk;
}

/* ── Main: get next token ────────────────────────────────────────── */

Token lexer_next(Lexer* lx) {
    lexer_skip_whitespace(lx);

    Token tk = {0};
    tk.loc = (SrcLoc){lx->line, lx->col, lx->filename};

    if (lx->pos >= lx->len) {
        tk.kind = TK_EOF;
        lx->has_more = false;
        return tk;
    }

    char c = lexer_peek_char(lx);

    /* numbers */
    if (isdigit((unsigned char)c))
        return lex_number(lx);

    /* interpolated strings: zi"..." — MUST be checked before plain
       identifiers, otherwise 'zi' would lex as a keyword-less ident */
    if (c == 'z' && lx->pos + 1 < lx->len && lx->src[lx->pos + 1] == 'i' &&
        lx->pos + 2 < lx->len && lx->src[lx->pos + 2] == '"')
        return lex_interp_string(lx);

    /* identifiers and keywords */
    if (isalpha((unsigned char)c) || c == '_')
        return lex_ident(lx);

    /* strings */
    if (c == '"' || c == '\'')
        return lex_string(lx, c);

    lexer_advance(lx);

    switch (c) {
        case '(': tk.kind = TK_LPAR;    snprintf(tk.text, sizeof(tk.text), "("); break;
        case ')': tk.kind = TK_RPAR;    snprintf(tk.text, sizeof(tk.text), ")"); break;
        case '[': tk.kind = TK_LBRACKET; snprintf(tk.text, sizeof(tk.text), "["); break;
        case ']': tk.kind = TK_RBRACKET; snprintf(tk.text, sizeof(tk.text), "]"); break;
        case '{': tk.kind = TK_LBRACE;   snprintf(tk.text, sizeof(tk.text), "{"); break;
        case '}': tk.kind = TK_RBRACE;   snprintf(tk.text, sizeof(tk.text), "}"); break;
        case ';': tk.kind = TK_SEMI;     snprintf(tk.text, sizeof(tk.text), ";"); break;
        case ',': tk.kind = TK_COMMA;    snprintf(tk.text, sizeof(tk.text), ","); break;
        case '.': tk.kind = TK_DOT;      snprintf(tk.text, sizeof(tk.text), "."); break;
        case '+':
            if (lexer_peek_char(lx) == '+') { lexer_advance(lx); tk.kind = TK_INC; snprintf(tk.text, sizeof(tk.text), "++"); }
            else if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_PLUS_ASSIGN; snprintf(tk.text, sizeof(tk.text), "+="); }
            else { tk.kind = TK_PLUS; snprintf(tk.text, sizeof(tk.text), "+"); }
            break;
        case '-':
            if (lexer_peek_char(lx) == '-') { lexer_advance(lx); tk.kind = TK_DEC; snprintf(tk.text, sizeof(tk.text), "--"); }
            else if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_MINUS_ASSIGN; snprintf(tk.text, sizeof(tk.text), "-="); }
            else if (lexer_peek_char(lx) == '>') { lexer_advance(lx); tk.kind = TK_ARROW; snprintf(tk.text, sizeof(tk.text), "->"); }
            else { tk.kind = TK_MINUS; snprintf(tk.text, sizeof(tk.text), "-"); }
            break;
        case '*':
            if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_STAR_ASSIGN; snprintf(tk.text, sizeof(tk.text), "*="); }
            else { tk.kind = TK_STAR; snprintf(tk.text, sizeof(tk.text), "*"); }
            break;
        case '/':
            if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_SLASH_ASSIGN; snprintf(tk.text, sizeof(tk.text), "/="); }
            else { tk.kind = TK_SLASH; snprintf(tk.text, sizeof(tk.text), "/"); }
            break;
        case '%': tk.kind = TK_PERCENT; snprintf(tk.text, sizeof(tk.text), "%%"); break;
        case '=':
            if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_EQ; snprintf(tk.text, sizeof(tk.text), "=="); }
            else if (lexer_peek_char(lx) == '>') { lexer_advance(lx); tk.kind = TK_FAT_ARROW; snprintf(tk.text, sizeof(tk.text), "=>"); }
            else { tk.kind = TK_ASSIGN; snprintf(tk.text, sizeof(tk.text), "="); }
            break;
        case '!':
            if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_NEQ; snprintf(tk.text, sizeof(tk.text), "!="); }
            else { tk.kind = TK_ERROR; snprintf(tk.text, sizeof(tk.text), "!"); }
            break;
        case '<':
            if (lexer_peek_char(lx) == '<') {
                lexer_advance(lx);
                if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_SHL_ASSIGN; snprintf(tk.text, sizeof(tk.text), "<<="); }
                else { tk.kind = TK_SHL; snprintf(tk.text, sizeof(tk.text), "<<"); }
            }
            else if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_LE; snprintf(tk.text, sizeof(tk.text), "<="); }
            else { tk.kind = TK_LT; snprintf(tk.text, sizeof(tk.text), "<"); }
            break;
        case '>':
            if (lexer_peek_char(lx) == '>') {
                lexer_advance(lx);
                if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_SHR_ASSIGN; snprintf(tk.text, sizeof(tk.text), ">>="); }
                else { tk.kind = TK_SHR; snprintf(tk.text, sizeof(tk.text), ">>"); }
            }
            else if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_GE; snprintf(tk.text, sizeof(tk.text), ">="); }
            else { tk.kind = TK_GT; snprintf(tk.text, sizeof(tk.text), ">"); }
            break;
        case '&':
            if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_AMP_ASSIGN; snprintf(tk.text, sizeof(tk.text), "&="); }
            else { tk.kind = TK_AMP; snprintf(tk.text, sizeof(tk.text), "&"); }
            break;
        case '^':
            if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_CARET_ASSIGN; snprintf(tk.text, sizeof(tk.text), "^="); }
            else { tk.kind = TK_CARET; snprintf(tk.text, sizeof(tk.text), "^"); }
            break;
        case '~': tk.kind = TK_TILDE; snprintf(tk.text, sizeof(tk.text), "~"); break;
        case '?': tk.kind = TK_QUESTION; snprintf(tk.text, sizeof(tk.text), "?"); break;
        case ':': tk.kind = TK_COLON; snprintf(tk.text, sizeof(tk.text), ":"); break;
        case '|':
            if (lexer_peek_char(lx) == '=') { lexer_advance(lx); tk.kind = TK_PIPE_ASSIGN; snprintf(tk.text, sizeof(tk.text), "|="); }
            else { tk.kind = TK_PIPE; snprintf(tk.text, sizeof(tk.text), "|"); }
            break;
        default:
            tk.kind = TK_ERROR;
            tk.text[0] = c;
            tk.text[1] = '\0';
            break;
    }

    return tk;
}

Token lexer_peek(Lexer* lx) {
    /* Save state, get next, restore state */
    size_t save_pos = lx->pos;
    int    save_line = lx->line;
    int    save_col = lx->col;
    bool   save_more = lx->has_more;
    Token  save_prev = lx->prev;

    Token tk = lexer_next(lx);

    lx->pos = save_pos;
    lx->line = save_line;
    lx->col = save_col;
    lx->has_more = save_more;
    lx->prev = save_prev;

    return tk;
}