#include "symbols.h"
#include <string.h>
#include <stdlib.h>

static unsigned int hash_str(const char* s) {
    unsigned int h = 5381;
    while (*s) h = ((h << 5) + h) + (unsigned char)*s++;
    return h % SYM_HASH_SIZE;
}

void sym_init(SymbolTable* st, Arena* arena) {
    st->arena = arena;
    st->scope_count = 0;
    memset(st->scopes, 0, sizeof(st->scopes));
}

void sym_push_scope(SymbolTable* st) {
    if (st->scope_count >= 64) return;
    Scope* sc = &st->scopes[st->scope_count];
    memset(sc->buckets, 0, sizeof(sc->buckets));
    sc->depth = st->scope_count;
    st->scope_count++;
}

void sym_pop_scope(SymbolTable* st) {
    if (st->scope_count <= 0) return;
    st->scope_count--;
    /* free all symbols in this scope */
    Scope* sc = &st->scopes[st->scope_count];
    for (int i = 0; i < SYM_HASH_SIZE; i++) {
        ZgSymbol* sym = sc->buckets[i];
        while (sym) {
            ZgSymbol* next = sym->next;
            free(sym);
            sym = next;
        }
        sc->buckets[i] = NULL;
    }
}

static ZgSymbol* sym_create(Arena* arena, const char* name, SymKind kind, ZgType* type) {
    (void)arena;
    ZgSymbol* s = (ZgSymbol*)calloc(1, sizeof(ZgSymbol));
    s->name = (char*)name;
    s->kind = kind;
    s->type = type;
    return s;
}

void sym_insert(SymbolTable* st, const char* name, SymKind kind, ZgType* type) {
    if (st->scope_count <= 0) return;
    Scope* sc = &st->scopes[st->scope_count - 1];
    unsigned int h = hash_str(name);

    ZgSymbol* s = sym_create(st->arena, name, kind, type);
    s->scope_depth = sc->depth;
    s->next = sc->buckets[h];
    sc->buckets[h] = s;
}

void sym_insert_func(SymbolTable* st, ZgFunc* fn) {
    if (st->scope_count <= 0) return;
    Scope* sc = &st->scopes[st->scope_count - 1];
    unsigned int h = hash_str(fn->name);

    ZgSymbol* s = sym_create(st->arena, fn->name, SYM_FUNC, fn->return_type);
    s->func_def = fn;
    s->scope_depth = sc->depth;
    s->loc = fn->loc;
    s->next = sc->buckets[h];
    sc->buckets[h] = s;
}

void sym_insert_struct(SymbolTable* st, ZgStruct* s_def) {
    if (st->scope_count <= 0) return;
    Scope* sc = &st->scopes[st->scope_count - 1];
    unsigned int h = hash_str(s_def->name);

    ZgSymbol* s = sym_create(st->arena, s_def->name, SYM_STRUCT, NULL);
    s->struct_def = s_def;
    s->scope_depth = sc->depth;
    s->loc = s_def->loc;
    s->next = sc->buckets[h];
    sc->buckets[h] = s;
}

ZgSymbol* sym_lookup(SymbolTable* st, const char* name) {
    /* search from innermost to outermost scope */
    for (int i = st->scope_count - 1; i >= 0; i--) {
        Scope* sc = &st->scopes[i];
        unsigned int h = hash_str(name);
        ZgSymbol* sym = sc->buckets[h];
        while (sym) {
            if (strcmp(sym->name, name) == 0)
                return sym;
            sym = sym->next;
        }
    }
    return NULL;
}

ZgType* sym_lookup_type(SymbolTable* st, const char* name) {
    for (int i = st->scope_count - 1; i >= 0; i--) {
        Scope* sc = &st->scopes[i];
        unsigned int h = hash_str(name);
        ZgSymbol* sym = sc->buckets[h];
        while (sym) {
            if (strcmp(sym->name, name) == 0 && sym->kind == SYM_STRUCT)
                return sym->type;
            sym = sym->next;
        }
    }
    return NULL;
}