#include "ast.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static void* xalloc(size_t n) {
    void* p = calloc(1, n);
    if (!p) { fprintf(stderr, "ast: out of memory\n"); exit(1); }
    return p;
}

ZgExpr* ast_expr(Arena* a, ExprKind kind, SrcLoc loc) {
    (void)a;
    ZgExpr* e = (ZgExpr*)xalloc(sizeof(ZgExpr));
    e->kind = kind;
    e->loc  = loc;
    return e;
}

ZgStmt* ast_stmt(Arena* a, StmtKind kind, SrcLoc loc) {
    (void)a;
    ZgStmt* s = (ZgStmt*)xalloc(sizeof(ZgStmt));
    s->kind = kind;
    s->loc  = loc;
    return s;
}

ZgType* ast_type(Arena* a, TypeKind kind) {
    (void)a;
    ZgType* t = (ZgType*)xalloc(sizeof(ZgType));
    t->kind = kind;
    return t;
}

ZgFunc* ast_func(Arena* a) {
    (void)a;
    return (ZgFunc*)xalloc(sizeof(ZgFunc));
}

ZgStruct* ast_struct(Arena* a) {
    (void)a;
    return (ZgStruct*)xalloc(sizeof(ZgStruct));
}

ZgDecl* ast_decl(Arena* a, DeclKind kind) {
    (void)a;
    ZgDecl* d = (ZgDecl*)xalloc(sizeof(ZgDecl));
    d->kind = kind;
    return d;
}

ZgProgram* ast_program(Arena* a) {
    ZgProgram* p = (ZgProgram*)xalloc(sizeof(ZgProgram));
    p->arena = a;
    return p;
}

void ast_add_arg(ZgExpr* call, ZgExpr* arg) {
    call->args = (ZgExpr**)realloc(call->args,
                   sizeof(ZgExpr*) * (size_t)(call->arg_count + 1));
    call->args[call->arg_count++] = arg;
}

void ast_add_elem(ZgExpr* list, ZgExpr* elem) {
    list->elements = (ZgExpr**)realloc(list->elements,
                       sizeof(ZgExpr*) * (size_t)(list->elem_count + 1));
    list->elements[list->elem_count++] = elem;
}

void ast_add_stmt(ZgStmt* block, ZgStmt* stmt) {
    block->stmts = (ZgStmt**)realloc(block->stmts,
                     sizeof(ZgStmt*) * (size_t)(block->stmt_count + 1));
    block->stmts[block->stmt_count++] = stmt;
}

void ast_add_decl(ZgProgram* prog, ZgDecl* decl) {
    prog->decls = (ZgDecl**)realloc(prog->decls,
                    sizeof(ZgDecl*) * (size_t)(prog->decl_count + 1));
    prog->decls[prog->decl_count++] = decl;
}