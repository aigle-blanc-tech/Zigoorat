#include "parser.h"
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdio.h>

/* ── Error reporting ─────────────────────────────────────────────── */

void parser_error(Parser* p, const char* fmt, ...) {
    if (p->suppress) return;   /* silent during speculative parsing */
    p->error_count++;
    if (p->error_count > 30) return;   /* stop flooding the console */

    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    /* targeted hint: backslash is the classic "\[" comment mistake */
    if (p->current.text[0] == '\\' && p->current.text[1] == '\0') {
        size_t len = strlen(msg);
        snprintf(msg + len, sizeof(msg) - len,
                 " — backslash is not Zigoorat syntax "
                 "(multi-line comments are [\" ... \"] with no escaping)");
    }

    /* token span for the caret underline */
    const char* tok  = NULL;
    int         tlen = 1;
    if (p->current.text[0]) {
        tok  = p->current.text;
        tlen = (int)strlen(tok);
    } else if (p->current.str_val) {
        tok  = p->current.str_val;
        tlen = (int)strlen(tok);
        if (tlen > 40) tlen = 40;      /* keep the caret readable */
    }

    srcdiag_report(&p->lexer.diag, "error", p->filename,
                   p->current.loc.line, p->current.loc.col,
                   msg, tok, tlen);
}

/* ── Token helpers ───────────────────────────────────────────────── */

static void parser_advance(Parser* p) {
    p->current = p->peek;
    p->peek = lexer_next(&p->lexer);
}

static bool parser_check(Parser* p, TokenKind kind) {
    return p->current.kind == kind;
}

static bool parser_match(Parser* p, TokenKind kind) {
    if (parser_check(p, kind)) {
        parser_advance(p);
        return true;
    }
    return false;
}

static Token parser_expect(Parser* p, TokenKind kind, const char* ctx) {
    if (!parser_check(p, kind)) {
        parser_error(p, "expected %s, got '%s'",
                     ctx, p->current.text[0] ? p->current.text : "<eof>");
        Token err = {0};
        return err;
    }
    Token t = p->current;  // Copy by value
    parser_advance(p);
    return t;
}

/* ── Type parsing ────────────────────────────────────────────────── */

static ZgType* parser_parse_type(Parser* p) {
    ZgType* t = NULL;

    if (parser_check(p, TK_INT_KW)) {
        t = ast_type(p->arena, TY_INT);
        parser_advance(p);
    } else if (parser_check(p, TK_FLOAT_KW)) {
        t = ast_type(p->arena, TY_FLOAT);
        parser_advance(p);
    } else if (parser_check(p, TK_STRING_KW)) {
        t = ast_type(p->arena, TY_STRING);
        parser_advance(p);
    } else if (parser_check(p, TK_BOOL_KW)) {
        t = ast_type(p->arena, TY_BOOL);
        parser_advance(p);
    } else if (parser_check(p, TK_VOID)) {
        t = ast_type(p->arena, TY_VOID);
        parser_advance(p);
    } else if (parser_check(p, TK_LIST)) {
        t = ast_type(p->arena, TY_LIST);
        parser_advance(p);
    } else if (parser_check(p, TK_SET)) {
        /* 'set K' / 'set K[V]' was REMOVED — dictionaries are 'dict'.
           Emit a guiding error, skip the legacy suffix so parsing can
           continue cleanly, and recover as TY_DICT. */
        parser_error(p, "'set' syntax was removed — declare dictionaries "
                        "with 'dict' (e.g. my_dict: dict;)");
        parser_advance(p);                        /* set */
        ZgType* junk_key = parser_parse_type(p);  /* skip key type */
        (void)junk_key;
        if (parser_check(p, TK_LBRACKET)) {
            parser_advance(p);                      /* [ */
            ZgType* junk_val = parser_parse_type(p);/* skip value type */
            (void)junk_val;
            parser_match(p, TK_RBRACKET);
        }
        return ast_type(p->arena, TY_DICT);       /* recover */
    } else if (parser_check(p, TK_IDENT) &&
               strcmp(p->current.str_val, "arr") == 0 &&
               p->peek.kind == TK_LBRACKET) {
        /* 'arr[T]' was REMOVED — array types are declared directly:
           int[], int[7], int[][]. Emit a guiding error and recover as
           the array type the code meant. */
        parser_error(p, "'arr[T]' was removed — declare arrays directly "
                        "(e.g. int[], int[7], int[][])");
        parser_advance(p);           /* arr */
        parser_advance(p);           /* [ */
        ZgType* inner = parser_parse_type(p);
        if (parser_check(p, TK_RBRACKET)) parser_advance(p);
        t = ast_type(p->arena, TY_INT_ARRAY);
        t->base = inner;
    } else if (parser_check(p, TK_IDENT) &&
               strcmp(p->current.str_val, "any") == 0) {
        /* any — dynamic return/value type (type position only;
           'any' remains usable as a normal identifier elsewhere) */
        t = ast_type(p->arena, TY_ANY);
        parser_advance(p);
    } else if (parser_check(p, TK_IDENT) &&
               strcmp(p->current.str_val, "dict") == 0) {
        /* dict — plain dictionary type (string keys):
           my_dict: dict;  (the old 'set K[V]' form is removed) */
        t = ast_type(p->arena, TY_DICT);
        parser_advance(p);
    } else if (parser_check(p, TK_IDENT)) {
        /* user-defined struct type */
        t = ast_type(p->arena, TY_STRUCT);
        t->struct_name = p->current.str_val;
        parser_advance(p);
    } else {
        parser_error(p, "expected type, got '%s'", p->current.text);
        return ast_type(p->arena, TY_VOID);
    }

    /* array suffixes: [] or [N] — only consume if it's clearly an array type */
    while (parser_check(p, TK_LBRACKET)) {
        /* Peek ahead: is this [] or [N]? If not, it's probably a block start */
        Token next = p->peek;
        if (next.kind == TK_RBRACKET) {
            /* empty array [] */
            parser_advance(p); /* [ */
            parser_advance(p); /* ] */
            ZgType* arr = ast_type(p->arena, TY_INT_ARRAY);
            arr->base = t;
            t = arr;
        } else if (next.kind == TK_INT) {
            /* [N] — verify the token after N is ']' before committing */
            size_t save_pos = p->lexer.pos;
            int save_line = p->lexer.line;
            int save_col = p->lexer.col;

            parser_advance(p);           /* '[' */
            int64_t size = p->current.int_val;   /* N — read BEFORE advancing */
            parser_advance(p);           /* N */

            if (parser_check(p, TK_RBRACKET)) {
                parser_advance(p);       /* ']' */
                ZgType* arr = ast_type(p->arena, TY_FIXED_ARRAY);
                arr->base = t;
                arr->size = size;
                t = arr;
            } else {
                /* Restore state — not a fixed array size */
                p->lexer.pos = save_pos;
                p->lexer.line = save_line;
                p->lexer.col = save_col;
                break;
            }
        } else {
            /* Not an array type — don't consume the bracket */
            break;
        }
    }

    /* union type: A | B */
    if (parser_check(p, TK_PIPE)) {
        parser_advance(p); /* | */
        ZgType* union_t = ast_type(p->arena, TY_UNION);
        union_t->base = t;
        union_t->second = parser_parse_type(p);
        t = union_t;
    }

    return t;
}

/* ── Expression parsing (precedence climbing) ────────────────────── */

static ZgExpr* parser_parse_expr(Parser* p);
static ZgExpr* parser_parse_unary(Parser* p);
static ZgExpr* parser_parse_postfix(Parser* p);
static ZgExpr* parser_parse_primary(Parser* p);
static ZgStmt* parser_parse_stmt(Parser* p);
static ZgStmt* parser_parse_block(Parser* p);

static ZgExpr* parser_parse_primary(Parser* p) {
    SrcLoc loc = p->current.loc;

    /* integer literal */
    if (parser_check(p, TK_INT)) {
        ZgExpr* e = ast_expr(p->arena, EXPR_INT_LIT, loc);
        e->int_val = p->current.int_val;
        parser_advance(p);
        return e;
    }

    /* float literal */
    if (parser_check(p, TK_FLOAT)) {
        ZgExpr* e = ast_expr(p->arena, EXPR_FLOAT_LIT, loc);
        e->float_val = p->current.float_val;
        parser_advance(p);
        return e;
    }

    /* string literal */
    if (parser_check(p, TK_STRING)) {
        ZgExpr* e = ast_expr(p->arena, EXPR_STRING_LIT, loc);
        e->str_val = p->current.str_val;
        parser_advance(p);
        return e;
    }

    /* interpolated string zi"..." — split into text/expr parts */
    if (parser_check(p, TK_INTERP_STRING)) {
        ZgExpr* e = ast_expr(p->arena, EXPR_INTERP, loc);
        e->str_val = p->current.str_val;
        parser_advance(p);

        /* Parse each {expr} segment with a sub-parser */
        const char* s = e->str_val;
        while (*s) {
            const char* open  = strchr(s, '{');
            /* literal text segment before the brace */
            size_t text_len = open ? (size_t)(open - s) : strlen(s);
            if (text_len > 0) {
                char* txt = (char*)arena_alloc(p->arena, text_len + 1, 1);
                memcpy(txt, s, text_len);
                txt[text_len] = '\0';
                e->interp_parts = realloc(e->interp_parts,
                    sizeof(*e->interp_parts) * (size_t)(e->interp_count + 1));
                e->interp_parts[e->interp_count].text = txt;
                e->interp_parts[e->interp_count].expr = NULL;
                e->interp_count++;
            }
            if (!open) break;

            const char* close = strchr(open, '}');
            if (!close) break;           /* unterminated — rest is text */

            size_t n = (size_t)(close - open - 1);
            char* esrc = (char*)arena_alloc(p->arena, n + 1, 1);
            memcpy(esrc, open + 1, n);
            esrc[n] = '\0';

            Parser sub;
            parser_init(&sub, esrc, p->filename, p->arena);
            ZgExpr* subexpr = parser_parse_expression(&sub);

            e->interp_parts = realloc(e->interp_parts,
                sizeof(*e->interp_parts) * (size_t)(e->interp_count + 1));
            e->interp_parts[e->interp_count].text = NULL;
            e->interp_parts[e->interp_count].expr = subexpr;
            e->interp_count++;

            s = close + 1;
        }
        return e;
    }

    /* if-expression (ternary form): if cond [then] else [else]
       — valid in expression position, e.g. assignments */
    if (parser_check(p, TK_IF)) {
        parser_advance(p); /* if */
        ZgExpr* e = ast_expr(p->arena, EXPR_BINARY, loc);
        snprintf(e->op, sizeof(e->op), "?");

        p->no_index++;                   /* '[' after cond is the then-block */
        e->left = parser_parse_expr(p);  /* condition */
        p->no_index--;

        parser_expect(p, TK_LBRACKET, "'[' after if condition");
        e->right = parser_parse_expr(p); /* then value */
        parser_expect(p, TK_RBRACKET, "']' after then value");

        if (parser_match(p, TK_ELSE)) {
            parser_expect(p, TK_LBRACKET, "'[' after else");
            e->operand = parser_parse_expr(p);
            parser_expect(p, TK_RBRACKET, "']' after else value");
        }
        return e;
    }

    /* boolean literals */
    if (parser_check(p, TK_TRUE)) {
        ZgExpr* e = ast_expr(p->arena, EXPR_BOOL_LIT, loc);
        e->bool_val = 1;
        parser_advance(p);
        return e;
    }
    if (parser_check(p, TK_FALSE)) {
        ZgExpr* e = ast_expr(p->arena, EXPR_BOOL_LIT, loc);
        e->bool_val = 0;
        parser_advance(p);
        return e;
    }

    /* this */
    if (parser_check(p, TK_THIS)) {
        ZgExpr* e = ast_expr(p->arena, EXPR_THIS, loc);
        parser_advance(p);
        return e;
    }

    /* Nil — the null literal */
    if (parser_check(p, TK_NIL)) {
        ZgExpr* e = ast_expr(p->arena, EXPR_NIL, loc);
        parser_advance(p);
        return e;
    }

    /* list literal: {expr, expr, ...} */
    if (parser_check(p, TK_LBRACE)) {
        ZgExpr* e = ast_expr(p->arena, EXPR_LIST_LIT, loc);
        parser_advance(p); /* { */
        if (!parser_check(p, TK_RBRACE)) {
            do {
                ZgExpr* elem = parser_parse_expr(p);
                ast_add_elem(e, elem);
            } while (parser_match(p, TK_COMMA));
        }
        parser_expect(p, TK_RBRACE, "'}' after list elements");
        return e;
    }

    /* identifier, function call, or struct initialization */
    if (parser_check(p, TK_IDENT)) {
        char* name = p->current.str_val;

        if (p->peek.kind == TK_LPAR) {
            /* Lookahead inside the parens to distinguish:
                 Name(field=value, ...)  → struct initialization
                 f(expr, ...)            → function call            */
            size_t sp   = p->lexer.pos;
            int    sl   = p->lexer.line;
            int    sc   = p->lexer.col;
            Token s_cur = p->current;
            Token s_pk  = p->peek;

            p->suppress++;
            parser_advance(p);                 /* ident */
            parser_advance(p);                 /* ( */
            bool is_struct_init =
                parser_check(p, TK_IDENT) && p->peek.kind == TK_ASSIGN;
            p->suppress--;

            /* restore token stream */
            p->lexer.pos = sp;  p->lexer.line = sl;  p->lexer.col = sc;
            p->current   = s_cur; p->peek = s_pk;

            if (is_struct_init) {
                parser_advance(p);             /* ident */
                ZgExpr* e = ast_expr(p->arena, EXPR_STRUCT_INIT, loc);
                e->name = name;
                parser_expect(p, TK_LPAR, "'('");
                if (!parser_check(p, TK_RPAR)) {
                    do {
                        Token fname = parser_expect(p, TK_IDENT, "field name");
                        parser_expect(p, TK_ASSIGN, "'=' in struct init");
                        ZgExpr* val = parser_parse_expr(p);
                        e->field_names = (char**)realloc(e->field_names,
                            sizeof(char*) * (size_t)(e->field_count + 1));
                        e->field_names[e->field_count] = fname.str_val;
                        e->field_values = (ZgExpr**)realloc(e->field_values,
                            sizeof(ZgExpr*) * (size_t)(e->field_count + 1));
                        e->field_values[e->field_count] = val;
                        e->field_count++;
                    } while (parser_match(p, TK_COMMA));
                }
                parser_expect(p, TK_RPAR, "')'");
                return e;
            }

            /* function call */
            parser_advance(p);                 /* ident */
            ZgExpr* call = ast_expr(p->arena, EXPR_CALL, loc);
            call->name = name;
            parser_expect(p, TK_LPAR, "'('");
            if (!parser_check(p, TK_RPAR)) {
                do {
                    ZgExpr* arg = parser_parse_expr(p);
                    ast_add_arg(call, arg);
                } while (parser_match(p, TK_COMMA));
            }
            parser_expect(p, TK_RPAR, "')'");
            return call;
        }

        /* plain identifier */
        ZgExpr* e = ast_expr(p->arena, EXPR_IDENT, loc);
        e->name = name;
        parser_advance(p);
        return e;
    }

    /* grouped expression / tuple */
    if (parser_check(p, TK_LPAR)) {
        parser_advance(p); /* ( */
        ZgExpr* e = parser_parse_expr(p);
        parser_expect(p, TK_RPAR, "')'");
        return e;
    }

    parser_error(p, "unexpected token '%s'", p->current.text);
    return ast_expr(p->arena, EXPR_INT_LIT, loc);
}

/* ── Speculative index parsing ────────────────────────────────────────
   Zigoorat uses [ ] for BOTH indexing (arr[0]) and blocks (if x [ ... ]).
   Disambiguation rule: a '[' attaches as an index ONLY if:
     1. it closes with ']' on the SAME line,
     2. the token after ']' is not 'else'/'elif' (block continuation),
     3. we are not inside a control-flow condition (no_index flag).
   Otherwise the lexer state is restored and the '[' starts a block.
   Returns a NEW INDEX node wrapping expr, or NULL if not an index. */

static ZgExpr* parser_try_index(Parser* p, ZgExpr* expr) {
    size_t save_pos  = p->lexer.pos;
    int    save_line = p->lexer.line;
    int    save_col  = p->lexer.col;
    Token  save_cur  = p->current;
    Token  save_pk   = p->peek;
    int    start_line = p->current.loc.line;

    p->suppress++;                       /* quiet probe */
    parser_advance(p);                   /* consume '[' */

    bool ok = false;
    bool is_slice = false;
    ZgExpr* idx = NULL;
    ZgExpr* end = NULL;

    if (parser_check(p, TK_RBRACKET)) {
        ok = false;                      /* empty [] is never a valid index */
    } else {
        idx = parser_parse_expr(p);
        /* [a:b] — full slice */
        if (parser_check(p, TK_COLON)) {
            parser_advance(p);           /* ':' */
            end = parser_parse_expr(p);
            is_slice = true;
        }
        /* index/slice must stay on one line and close with ']' */
        ok = (p->lexer.line == start_line) &&
             parser_check(p, TK_RBRACKET);
    }

    if (ok) {
        parser_advance(p);               /* consume ']' */
        /* a following else/elif means this was a block, not an index */
        if (parser_check(p, TK_ELSE) || parser_check(p, TK_ELIF))
            ok = false;
    }

    p->suppress--;

    if (ok) {
        /* wrap in a NEW node — never copy in place (would self-reference) */
        ZgExpr* e = ast_expr(p->arena, EXPR_INDEX, expr->loc);
        e->left  = expr;
        e->index = idx;                  /* slice start (NULL for [:b]) */
        if (is_slice) {
            e->operand = end;            /* slice end */
            snprintf(e->op, sizeof(e->op), ":");
        }
        return e;
    }

    /* not an index — restore full lexer state */
    p->lexer.pos  = save_pos;
    p->lexer.line = save_line;
    p->lexer.col  = save_col;
    p->current    = save_cur;
    p->peek       = save_pk;
    return NULL;
}

static ZgExpr* parser_parse_postfix(Parser* p) {
    ZgExpr* expr = parser_parse_primary(p);

    for (;;) {
        SrcLoc loc = p->current.loc;

        /* member access: expr.name */
        if (parser_check(p, TK_DOT)) {
            parser_advance(p); /* . */
            Token member = parser_expect(p, TK_IDENT, "member name after '.'");
            ZgExpr* e = ast_expr(p->arena, EXPR_MEMBER, loc);
            e->left = expr;
            e->name = member.str_val;
            expr = e;
            continue;
        }

        /* slice: expr[:]  (must be checked before index/speculation) */
        if (parser_check(p, TK_LBRACKET) && p->peek.kind == TK_COLON) {
            parser_advance(p); /* [ */
            parser_advance(p); /* : */
            parser_expect(p, TK_RBRACKET, "']' after ':' in slice");
            ZgExpr* e = ast_expr(p->arena, EXPR_INDEX, loc);
            e->left  = expr;
            e->index = NULL;
            snprintf(e->op, sizeof(e->op), ":");
            expr = e;
            continue;
        }

        /* index: expr[index] — speculative (see parser_try_index) */
        if (parser_check(p, TK_LBRACKET) && !p->no_index) {
            ZgExpr* indexed = parser_try_index(p, expr);
            if (!indexed)
                break;                   /* '[' starts a block — stop postfix */
            expr = indexed;
            continue;
        }

        /* method call: expr.method(args) */
        if (parser_check(p, TK_LPAR) && expr->kind == EXPR_MEMBER) {
            char* method = expr->name;
            ZgExpr* obj  = expr->left;
            parser_advance(p);           /* ( */
            ZgExpr* call = ast_expr(p->arena, EXPR_CALL, loc);
            call->left = obj;            /* callee object  */
            call->name = method;         /* method name    */
            if (!parser_check(p, TK_RPAR)) {
                do {
                    ZgExpr* arg = parser_parse_expr(p);
                    ast_add_arg(call, arg);
                } while (parser_match(p, TK_COMMA));
            }
            parser_expect(p, TK_RPAR, "')'");
            expr = call;
            continue;
        }

        /* postfix increment/decrement: x++ / x-- */
        if (parser_check(p, TK_INC) || parser_check(p, TK_DEC)) {
            ZgExpr* e = ast_expr(p->arena, EXPR_POSTFIX, loc);
            snprintf(e->op, sizeof(e->op), "%.2s", p->current.text);
            e->operand = expr;
            parser_advance(p);
            expr = e;
            continue;
        }

        /* type cast: expr as Type */
        if (parser_check(p, TK_AS)) {
            parser_advance(p);           /* as */
            ZgType* cast_t = parser_parse_type(p);
            ZgExpr* e = ast_expr(p->arena, EXPR_UNARY, loc);
            snprintf(e->op, sizeof(e->op), "as");
            e->operand = expr;
            e->type    = cast_t;
            expr = e;
            continue;
        }

        break;
    }

    return expr;
}

static ZgExpr* parser_parse_unary(Parser* p) {
    if (parser_check(p, TK_MINUS) || parser_check(p, TK_NOT) ||
        parser_check(p, TK_TILDE) || parser_check(p, TK_INC) ||
        parser_check(p, TK_DEC)) {
        SrcLoc loc = p->current.loc;
        const char* op = "?";
        if (parser_check(p, TK_MINUS)) op = "-";
        else if (parser_check(p, TK_NOT))  op = "!";
        else if (parser_check(p, TK_TILDE))op = "~";
        else if (parser_check(p, TK_INC))  op = "++";
        else                               op = "--";
        parser_advance(p);
        ZgExpr* e = ast_expr(p->arena, EXPR_UNARY, loc);
        snprintf(e->op, sizeof(e->op), "%s", op);
        e->operand = parser_parse_unary(p);
        return e;
    }
    return parser_parse_postfix(p);
}

/* Precedence levels (lowest to highest), C-like:
   1: or
   2: and
   3: |   (bitwise or)
   4: ^
   5: &
   6: == !=
   7: < > <= >=
   8: << >>
   9: + -
   10: * / %
   11: unary - not ~ ++ -- (handled in parser_parse_unary)
*/

static ZgExpr* parser_parse_binary(Parser* p, int min_prec) {
    static const int prec_table[] = {
        [TK_OR]    = 1,
        [TK_AND]   = 2,
        [TK_PIPE]  = 3,
        [TK_CARET] = 4,
        [TK_AMP]   = 5,
        [TK_EQ]    = 6, [TK_NEQ] = 6,
        [TK_LT]    = 7, [TK_GT] = 7, [TK_LE] = 7, [TK_GE] = 7,
        [TK_SHL]   = 8, [TK_SHR] = 8,
        [TK_PLUS]  = 9, [TK_MINUS] = 9,
        [TK_STAR]  = 10, [TK_SLASH] = 10, [TK_PERCENT] = 10,
    };

    ZgExpr* left = parser_parse_unary(p);

    while (p->current.kind < TK_EOF &&
           p->current.kind < (int)(sizeof(prec_table)/sizeof(prec_table[0]))) {
        int prec = prec_table[p->current.kind];
        if (prec == 0 || prec < min_prec) break;

        SrcLoc loc = p->current.loc;
        TokenKind op_kind = p->current.kind;
        char op_text[20];

        /* keywords carry no token text — map them to C operators */
        if (op_kind == TK_AND)      snprintf(op_text, sizeof(op_text), "&&");
        else if (op_kind == TK_OR)  snprintf(op_text, sizeof(op_text), "||");
        else {
            snprintf(op_text, sizeof(op_text), "%s", p->current.text);
            op_text[sizeof(op_text) - 1] = '\0';
        }

        parser_advance(p);

        ZgExpr* right = parser_parse_binary(p, prec + 1);

        ZgExpr* e = ast_expr(p->arena, EXPR_BINARY, loc);
        snprintf(e->op, sizeof(e->op), "%.3s", op_text);
        e->left = left;
        e->right = right;
        left = e;
    }

    return left;
}

static ZgExpr* parser_parse_expr(Parser* p) {
    ZgExpr* e = parser_parse_binary(p, 1);

    /* C-style ternary:  cond ? then : else
       (node layout matches the if-expression: left/right/operand) */
    if (parser_check(p, TK_QUESTION)) {
        parser_advance(p);               /* '?' */
        ZgExpr* t = ast_expr(p->arena, EXPR_BINARY, e->loc);
        snprintf(t->op, sizeof(t->op), "?");
        t->left = e;
        t->right = parser_parse_expr(p);
        parser_expect(p, TK_COLON, "':' in ternary expression");
        t->operand = parser_parse_expr(p);
        return t;
    }

    return e;
}

/* ── Statement parsing ───────────────────────────────────────────── */

static ZgStmt* parser_parse_block(Parser* p) {
    ZgStmt* block = ast_stmt(p->arena, STMT_BLOCK, p->current.loc);
    parser_expect(p, TK_LBRACKET, "'[' to start block");

    /* A block ends at ']' — or implicitly at 'else'/'elif' (pattern 14
       style: if x [ stmts else [ ... ]) */
    while (!parser_check(p, TK_RBRACKET) && !parser_check(p, TK_EOF) &&
           !parser_check(p, TK_ELSE)     && !parser_check(p, TK_ELIF)) {
        size_t pos_before = p->lexer.pos;
        ZgStmt* stmt = parser_parse_stmt(p);
        if (stmt) ast_add_stmt(block, stmt);

        /* progress guarantee: never spin on unparsable input */
        if (p->lexer.pos == pos_before &&
            !parser_check(p, TK_RBRACKET) && !parser_check(p, TK_EOF)) {
            parser_error(p, "skipping unexpected token '%s'",
                         p->current.str_val ? p->current.str_val :
                         (p->current.text[0] ? p->current.text : "?"));
            parser_advance(p);
        }
    }

    /* ']' is optional when the block ended implicitly at else/elif */
    if (!parser_check(p, TK_ELSE) && !parser_check(p, TK_ELIF))
        parser_expect(p, TK_RBRACKET, "']' to end block");
    return block;
}

static ZgStmt* parser_parse_if(Parser* p) {
    SrcLoc loc = p->current.loc;
    ZgStmt* stmt = ast_stmt(p->arena, STMT_IF, loc);

    parser_advance(p); /* if */
    p->no_index++;                 /* '[' after condition starts the block */
    stmt->cond = parser_parse_expr(p);
    p->no_index--;
    stmt->then_block = parser_parse_block(p);

    /* elif chains */
    ZgStmt* tail = stmt;
    while (parser_check(p, TK_ELIF)) {
        parser_advance(p); /* elif */
        ZgStmt* elif_stmt = ast_stmt(p->arena, STMT_IF, p->current.loc);
        p->no_index++;
        elif_stmt->cond = parser_parse_expr(p);
        p->no_index--;
        elif_stmt->then_block = parser_parse_block(p);
        tail->else_block = elif_stmt;
        tail = elif_stmt;
    }

    if (parser_check(p, TK_ELSE)) {
        parser_advance(p); /* else */
        tail->else_block = parser_parse_block(p);
    }

    parser_match(p, TK_SEMI);      /* trailing ';' optional */
    return stmt;
}

static ZgStmt* parser_parse_while(Parser* p) {
    SrcLoc loc = p->current.loc;
    ZgStmt* stmt = ast_stmt(p->arena, STMT_WHILE, loc);

    parser_advance(p); /* while */
    p->no_index++;
    stmt->cond = parser_parse_expr(p);
    p->no_index--;
    stmt->then_block = parser_parse_block(p);

    parser_match(p, TK_SEMI);
    return stmt;
}

static ZgStmt* parser_parse_loop(Parser* p) {
    SrcLoc loc = p->current.loc;
    ZgStmt* stmt = ast_stmt(p->arena, STMT_LOOP_RANGE, loc);

    parser_advance(p); /* loop */

    /* loop var : type  [, var2 : type2]  (two vars for dict k+v loops) */
    Token var_tok = parser_expect(p, TK_IDENT, "loop variable name");
    stmt->loop_var = var_tok.str_val;
    parser_expect(p, TK_COLON, "':' after loop variable");
    stmt->loop_var_type = parser_parse_type(p);

    if (parser_match(p, TK_COMMA)) {
        Token var2_tok = parser_expect(p, TK_IDENT,
                                       "second loop variable name");
        stmt->loop_var2 = var2_tok.str_val;
        parser_expect(p, TK_COLON, "':' after second loop variable");
        stmt->loop_var_type2 = parser_parse_type(p);
    }

    /* in start : end  OR  = start : end */
    if (parser_check(p, TK_IN)) {
        parser_advance(p); /* in */
    } else if (parser_check(p, TK_ASSIGN)) {
        parser_advance(p); /* = */
    } else {
        parser_error(p, "expected 'in' or '=' in loop");
    }

    /* Range bounds MAY contain indexing (e.g. 'loop k,v in mylist[index]')
       — speculative index parsing applies here (same-line ']' rule), so a
       following '[' still starts the body block. */
    ZgExpr* bound = parser_parse_expr(p);
    if (parser_match(p, TK_COLON)) {
        /* two bounds: in A : B */
        stmt->range_start = bound;
        stmt->range_end   = parser_parse_expr(p);
    } else {
        /* single bound: in N  →  iterate 0 : N  (pattern 5) */
        ZgExpr* zero = ast_expr(p->arena, EXPR_INT_LIT, loc);
        zero->int_val = 0;
        stmt->range_end   = bound;
        stmt->range_start = zero;
    }

    stmt->then_block = parser_parse_block(p);
    parser_match(p, TK_SEMI);
    return stmt;
}

static ZgStmt* parser_parse_match(Parser* p) {
    SrcLoc loc = p->current.loc;
    ZgStmt* stmt = ast_stmt(p->arena, STMT_MATCH, loc);

    parser_advance(p); /* match */
    p->no_index++;
    stmt->match_subject = parser_parse_expr(p);
    p->no_index--;

    /* match uses [ ] brackets like blocks */
    parser_expect(p, TK_LBRACKET, "'[' after match subject");

    while (!parser_check(p, TK_RBRACKET) && !parser_check(p, TK_EOF)) {
        size_t pos_before = p->lexer.pos;

        /* default => ... */
        if (parser_check(p, TK_DEFAULT)) {
            parser_advance(p);
            parser_expect(p, TK_FAT_ARROW, "'=>' after 'default'");
            stmt->match_default = parser_parse_stmt(p);
            parser_match(p, TK_SEMI);
            if (p->lexer.pos == pos_before) parser_advance(p);
            continue;
        }

        /* pattern => stmt */
        ZgExpr* pattern = parser_parse_expr(p);
        parser_expect(p, TK_FAT_ARROW, "'=>' after match pattern");

        stmt->match_cases = realloc(stmt->match_cases,
            sizeof(*stmt->match_cases) * (size_t)(stmt->match_case_count + 1));
        stmt->match_cases[stmt->match_case_count].pattern = pattern;
        stmt->match_cases[stmt->match_case_count].is_default = 0;
        stmt->match_cases[stmt->match_case_count].body = parser_parse_stmt(p);
        stmt->match_case_count++;
        parser_match(p, TK_SEMI);

        if (p->lexer.pos == pos_before) parser_advance(p);
    }

    parser_expect(p, TK_RBRACKET, "']' to end match");
    parser_match(p, TK_SEMI);
    return stmt;
}

static ZgStmt* parser_parse_return(Parser* p) {
    SrcLoc loc = p->current.loc;
    ZgStmt* stmt = ast_stmt(p->arena, STMT_RETURN, loc);
    parser_advance(p); /* return */

    if (!parser_check(p, TK_SEMI) && !parser_check(p, TK_RBRACKET)) {
        stmt->expr = parser_parse_expr(p);
    }

    parser_match(p, TK_SEMI);
    return stmt;
}

static ZgStmt* parser_parse_import(Parser* p) {
    SrcLoc loc = p->current.loc;
    ZgStmt* stmt = ast_stmt(p->arena, STMT_IMPORT, loc);
    parser_advance(p); /* zig */
    Token mod = parser_expect(p, TK_IDENT, "module name after 'zig'");
    stmt->module_name = mod.str_val;
    parser_expect(p, TK_SEMI, "';' after import");
    return stmt;
}

static ZgStmt* parser_parse_var_decl(Parser* p, int is_const) {
    SrcLoc loc = p->current.loc;
    ZgStmt* stmt = ast_stmt(p->arena, STMT_VAR_DECL, loc);
    stmt->is_const = is_const;

    Token name_tok = parser_expect(p, TK_IDENT, "variable name");
    stmt->name = name_tok.str_val;

    parser_expect(p, TK_COLON, "':' after variable name");
    stmt->type = parser_parse_type(p);

    if (parser_match(p, TK_ASSIGN)) {
        stmt->init = parser_parse_expr(p);
    } else if (is_const) {
        parser_error(p, "const declaration requires an initializer");
    }

    parser_expect(p, TK_SEMI, "';' after variable declaration");
    return stmt;
}

static ZgStmt* parser_parse_assign(Parser* p, ZgExpr* target) {
    SrcLoc loc = p->current.loc;
    ZgStmt* stmt = ast_stmt(p->arena, STMT_ASSIGN, loc);

    stmt->target = target;

    /* check for compound assignment — store operator as literal pointer
       (stmt->name doubles as the operator for STMT_ASSIGN).
       NOTE: each branch consumes its operator token exactly once. */
    if (parser_check(p, TK_PLUS_ASSIGN)) {
        stmt->name = "+=";
        parser_advance(p);
    } else if (parser_check(p, TK_MINUS_ASSIGN)) {
        stmt->name = "-=";
        parser_advance(p);
    } else if (parser_check(p, TK_STAR_ASSIGN)) {
        stmt->name = "*=";
        parser_advance(p);
    } else if (parser_check(p, TK_SLASH_ASSIGN)) {
        stmt->name = "/=";
        parser_advance(p);
    } else if (parser_check(p, TK_AMP_ASSIGN)) {
        stmt->name = "&=";
        parser_advance(p);
    } else if (parser_check(p, TK_CARET_ASSIGN)) {
        stmt->name = "^=";
        parser_advance(p);
    } else if (parser_check(p, TK_PIPE_ASSIGN)) {
        stmt->name = "|=";
        parser_advance(p);
    } else if (parser_check(p, TK_SHL_ASSIGN)) {
        stmt->name = "<<=";
        parser_advance(p);
    } else if (parser_check(p, TK_SHR_ASSIGN)) {
        stmt->name = ">>=";
        parser_advance(p);
    } else {
        parser_expect(p, TK_ASSIGN, "'=' in assignment");  /* advances */
        stmt->name = "=";
    }

    stmt->value = parser_parse_expr(p);
    parser_expect(p, TK_SEMI, "';' after assignment");
    return stmt;
}

static ZgStmt* parser_parse_do_while(Parser* p) {
    SrcLoc loc = p->current.loc;
    ZgStmt* stmt = ast_stmt(p->arena, STMT_DO_WHILE, loc);

    parser_advance(p);                   /* do */
    stmt->then_block = parser_parse_block(p);
    parser_expect(p, TK_WHILE, "'while' after do block");
    stmt->cond = parser_parse_expr(p);
    parser_expect(p, TK_SEMI, "';' after do-while");
    return stmt;
}

/* ztry [ try-body ]
   [ zcatch [err: string] [ catch-body ] ]
   [ zfinally [ finally-body ] ]  ;
   - The error binding is optional: both
       zcatch [ ... ]  and  zcatch err: string [ ... ]  are valid.
   - zcatch may be omitted when zfinally is present:
       ztry [ ... ] zfinally [ ... ]            */
static ZgStmt* parser_parse_try(Parser* p) {
    SrcLoc loc = p->current.loc;
    ZgStmt* stmt = ast_stmt(p->arena, STMT_TRY, loc);

    parser_advance(p);                   /* ztry */
    stmt->then_block = parser_parse_block(p);

    if (parser_check(p, TK_ZCATCH)) {
        parser_advance(p);               /* zcatch */

        /* optional error-variable binding */
        if (parser_check(p, TK_IDENT)) {
            Token nm = parser_expect(p, TK_IDENT, "error variable name");
            stmt->name = nm.str_val;
            if (parser_match(p, TK_COLON)) {
                ZgType* t = parser_parse_type(p);
                if (t->kind != TY_STRING)
                    parser_error(p, "error variable must be of type string");
            }
        }
        stmt->else_block = parser_parse_block(p);
    } else if (!parser_check(p, TK_ZFINALLY)) {
        parser_error(p,
            "'zcatch' or 'zfinally' expected after ztry block");
    }

    if (parser_match(p, TK_ZFINALLY)) {
        stmt->finally_block = parser_parse_block(p);
    }

    parser_match(p, TK_SEMI);
    return stmt;
}

static ZgStmt* parser_parse_stmt(Parser* p) {
    SrcLoc loc = p->current.loc;

    switch (p->current.kind) {
        case TK_IF:
            return parser_parse_if(p);
        case TK_WHILE:
            return parser_parse_while(p);
        case TK_DO:
            return parser_parse_do_while(p);
        case TK_ZTRY:
            return parser_parse_try(p);
        case TK_LOOP:
            return parser_parse_loop(p);
        case TK_MATCH:
            return parser_parse_match(p);
        case TK_RETURN:
            return parser_parse_return(p);
        case TK_ZIG:
            return parser_parse_import(p);
        case TK_BREAK: {
            ZgStmt* s = ast_stmt(p->arena, STMT_BREAK, loc);
            parser_advance(p);
            parser_match(p, TK_SEMI);
            return s;
        }
        case TK_CONTINUE: {
            ZgStmt* s = ast_stmt(p->arena, STMT_CONTINUE, loc);
            parser_advance(p);
            parser_match(p, TK_SEMI);
            return s;
        }
        default:
            break;
    }

    /* const declaration: const name: type = init; */
    if (parser_check(p, TK_CONST)) {
        parser_advance(p);
        if (!parser_check(p, TK_IDENT) || p->peek.kind != TK_COLON)
            parser_error(p, "expected 'name: type' after 'const'");
        return parser_parse_var_decl(p, 1);
    }

    /* variable declaration: name: type ... */
    if (parser_check(p, TK_IDENT) && p->peek.kind == TK_COLON) {
        return parser_parse_var_decl(p, 0);
    }

    /* Expression or assignment */
    ZgExpr* expr = parser_parse_expr(p);

    /* Check for assignment (plain or compound) */
    if (parser_check(p, TK_ASSIGN)      || parser_check(p, TK_PLUS_ASSIGN) ||
        parser_check(p, TK_MINUS_ASSIGN)|| parser_check(p, TK_STAR_ASSIGN) ||
        parser_check(p, TK_SLASH_ASSIGN)|| parser_check(p, TK_AMP_ASSIGN) ||
        parser_check(p, TK_CARET_ASSIGN)|| parser_check(p, TK_PIPE_ASSIGN)||
        parser_check(p, TK_SHL_ASSIGN)  || parser_check(p, TK_SHR_ASSIGN)) {
        return parser_parse_assign(p, expr);
    }

    /* Expression statement */
    ZgStmt* stmt = ast_stmt(p->arena, STMT_EXPR, loc);
    stmt->expr = expr;
    parser_match(p, TK_SEMI);
    return stmt;
}

/* ── Function definition ─────────────────────────────────────────── */

static ZgFunc* parser_parse_func(Parser* p, bool is_method) {
    SrcLoc loc = p->current.loc;
    ZgFunc* fn = ast_func(p->arena);
    fn->loc = loc;
    fn->is_method = is_method;

    parser_advance(p); /* fn */

    Token name_tok = parser_expect(p, TK_IDENT, "function name");
    fn->name = name_tok.str_val;

    parser_expect(p, TK_LPAR, "'(' after function name");

    /* parse parameters */
    if (!parser_check(p, TK_RPAR)) {
        do {
            /* 'this' parameter — only valid inside struct definitions */
            if (parser_check(p, TK_THIS)) {
                if (!is_method)
                    parser_error(p,
                        "'this' is only allowed in struct methods and "
                        "constructors (_init)");
                parser_advance(p);
                fn->params = realloc(fn->params,
                    sizeof(*fn->params) * (size_t)(fn->param_count + 1));
                fn->params[fn->param_count].name = "this";
                fn->params[fn->param_count].type = NULL;
                fn->param_count++;
                continue;
            }

            Token pname = parser_expect(p, TK_IDENT, "parameter name");
            parser_expect(p, TK_COLON, "':' after parameter name");
            ZgType* ptype = parser_parse_type(p);

            fn->params = realloc(fn->params,
                sizeof(*fn->params) * (size_t)(fn->param_count + 1));
            fn->params[fn->param_count].name = pname.str_val;
            fn->params[fn->param_count].type = ptype;
            fn->param_count++;
        } while (parser_match(p, TK_COMMA));
    }

    parser_expect(p, TK_RPAR, "')' after parameters");

    /* return type: -> type  (MANDATORY — no implicit void) */
    if (parser_match(p, TK_ARROW)) {
        fn->return_type = parser_parse_type(p);
    } else {
        parser_error(p, "%s '%s' must declare a return type "
                        "(use '-> type', or '-> void' for none)",
                     is_method ? "struct method" : "function",
                     fn->name ? fn->name : "?");
        fn->return_type = ast_type(p->arena, TY_VOID);   /* recover */
    }

    /* body: [ ... ] */
    fn->body = parser_parse_block(p);

    parser_match(p, TK_SEMI);
    return fn;
}

/* ── Struct definition ───────────────────────────────────────────── */

static ZgStruct* parser_parse_struct(Parser* p) {
    SrcLoc loc = p->current.loc;
    ZgStruct* s = ast_struct(p->arena);
    s->loc = loc;

    parser_advance(p); /* struct */
    Token name_tok = parser_expect(p, TK_IDENT, "struct name");
    s->name = name_tok.str_val;

    /* struct names are case-sensitive and must start with an UPPERCASE
       letter — never a digit or lowercase */
    if (s->name && !(s->name[0] >= 'A' && s->name[0] <= 'Z')) {
        parser_error(p, "struct name '%s' must start with an uppercase "
                        "letter (struct names are case-sensitive)",
                     s->name);
    }

    parser_expect(p, TK_LBRACKET, "'[' to start struct body");

    while (!parser_check(p, TK_RBRACKET) && !parser_check(p, TK_EOF)) {
        size_t pos_before = p->lexer.pos;

        /* method definition inside struct */
        if (parser_check(p, TK_FN)) {
            ZgFunc* method = parser_parse_func(p, true);

            /* Language rule: every struct method — including the _init
               constructor — must declare 'this' as its FIRST parameter */
            if (method->param_count == 0 ||
                strcmp(method->params[0].name, "this") != 0) {
                parser_error(p,
                    "struct method '%s' must declare 'this' as its first parameter",
                    method->name ? method->name : "?");
            }

            s->methods = realloc(s->methods,
                sizeof(ZgFunc*) * (size_t)(s->method_count + 1));
            s->methods[s->method_count++] = method;
            continue;
        }

        /* field: name: type; */
        Token fname = parser_expect(p, TK_IDENT, "field name");
        parser_expect(p, TK_COLON, "':' after field name");
        ZgType* ftype = parser_parse_type(p);

        s->fields = realloc(s->fields,
            sizeof(FieldDef) * (size_t)(s->field_count + 1));
        s->fields[s->field_count].name = fname.str_val;
        s->fields[s->field_count].type = ftype;
        s->fields[s->field_count].default_val = NULL;

        /* optional default value */
        if (parser_match(p, TK_ASSIGN)) {
            s->fields[s->field_count].default_val = parser_parse_expr(p);
        }

        parser_expect(p, TK_SEMI, "';' after field declaration");
        s->field_count++;

        /* progress guarantee */
        if (p->lexer.pos == pos_before) parser_advance(p);
    }

    parser_expect(p, TK_RBRACKET, "']' to end struct");
    parser_match(p, TK_SEMI);
    return s;
}

/* ── Top-level declaration ───────────────────────────────────────── */

static ZgDecl* parser_parse_decl(Parser* p) {
    SrcLoc loc = p->current.loc;

    if (parser_check(p, TK_FN)) {
        ZgFunc* fn = parser_parse_func(p, false);
        ZgDecl* d = ast_decl(p->arena, DECL_FUNC);
        d->func = fn;
        d->loc = loc;
        return d;
    }

    if (parser_check(p, TK_STRUCT)) {
        ZgStruct* s = parser_parse_struct(p);
        ZgDecl* d = ast_decl(p->arena, DECL_STRUCT);
        d->strct = s;
        d->loc = loc;
        return d;
    }

    if (parser_check(p, TK_ZIG)) {
        ZgStmt* stmt = parser_parse_import(p);
        ZgDecl* d = ast_decl(p->arena, DECL_IMPORT);
        d->stmt = stmt;
        d->import_name = stmt->module_name;
        d->loc = loc;
        return d;
    }

    /* top-level variable declaration or statement */
    ZgStmt* stmt = parser_parse_stmt(p);
    ZgDecl* d = ast_decl(p->arena, DECL_STMT);
    d->stmt = stmt;
    d->loc = loc;
    return d;
}

/* ── Public API ──────────────────────────────────────────────────── */

void parser_init(Parser* p, const char* source, const char* filename, Arena* arena) {
    p->arena = arena;
    p->filename = filename;
    p->error_count = 0;
    p->suppress = 0;
    p->no_index = 0;
    lexer_init(&p->lexer, source, filename, arena);
    /* prime the token stream */
    p->current = lexer_next(&p->lexer);
    p->peek    = lexer_next(&p->lexer);
}

ZgExpr* parser_parse_expression(Parser* p) {
    return parser_parse_expr(p);
}

ZgProgram* parser_parse_program(Parser* p) {
    ZgProgram* prog = ast_program(p->arena);

    while (!parser_check(p, TK_EOF)) {
        size_t pos_before = p->lexer.pos;
        ZgDecl* d = parser_parse_decl(p);
        if (d) ast_add_decl(prog, d);

        /* progress guarantee: never spin on unparsable input */
        if (p->lexer.pos == pos_before) {
            parser_error(p, "cannot parse token '%s' — skipping",
                         p->current.str_val ? p->current.str_val :
                         (p->current.text[0] ? p->current.text : "?"));
            parser_advance(p);
        }
        if (p->error_count > 50) break;   /* hard cap */
    }

    /* fold in lexer-level errors (e.g. unterminated comments) so the
       driver fails the compilation */
    p->error_count += p->lexer.lex_errors;

    return prog;
}