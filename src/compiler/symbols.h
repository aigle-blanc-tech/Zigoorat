#ifndef ZG_SYMBOLS_H
#define ZG_SYMBOLS_H

#include "ast.h"
#include <stdint.h>

/* ── Symbol kinds ────────────────────────────────────────────────── */

typedef enum {
    SYM_VAR,
    SYM_FUNC,
    SYM_STRUCT,
    SYM_PARAM,
    SYM_BUILTIN
} SymKind;

typedef struct ZgSymbol {
    struct ZgSymbol* next;       /* hash chain */
    char*            name;
    SymKind          kind;
    ZgType*          type;
    int              scope_depth;
    int64_t          slot;       /* stack/register slot */
    SrcLoc           loc;        /* where it was first declared */

    /* for functions */
    ZgFunc*          func_def;

    /* for structs */
    ZgStruct*        struct_def;

    /* for builtins */
    int              builtin_id;
} ZgSymbol;

/* ── Scope ───────────────────────────────────────────────────────── */

#define SYM_HASH_SIZE 256

typedef struct {
    ZgSymbol* buckets[SYM_HASH_SIZE];
    int       depth;
} Scope;

/* ── Symbol table ────────────────────────────────────────────────── */

typedef struct {
    Scope  scopes[64];       /* max 64 nesting levels */
    int    scope_count;
    Arena* arena;
} SymbolTable;

void sym_init(SymbolTable* st, Arena* arena);
void sym_push_scope(SymbolTable* st);
void sym_pop_scope(SymbolTable* st);
void sym_insert(SymbolTable* st, const char* name, SymKind kind, ZgType* type);
void sym_insert_func(SymbolTable* st, ZgFunc* fn);
void sym_insert_struct(SymbolTable* st, ZgStruct* s);
ZgSymbol* sym_lookup(SymbolTable* st, const char* name);
ZgType*   sym_lookup_type(SymbolTable* st, const char* name);

#endif /* ZG_SYMBOLS_H */