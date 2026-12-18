#ifndef ZG_AST_H
#define ZG_AST_H

#include "utils/arena.h"
#include <stdint.h>

/* ── Token / Source location ─────────────────────────────────────── */

typedef struct {
    int line;
    int col;
    const char* file;
} SrcLoc;

/* ── Type System ─────────────────────────────────────────────────── */

typedef enum {
    TY_VOID,
    TY_INT,
    TY_FLOAT,
    TY_BOOL,
    TY_STRING,
    TY_LIST,          /* heterogeneous list */
    TY_INT_ARRAY,     /* int[] */
    TY_FIXED_ARRAY,   /* int[N] */
    TY_DICT,          /* set K[V] */
    TY_STRUCT,        /* user-defined struct */
    TY_UNION,         /* A | B */
    TY_ANY            /* dynamic value: fn f() -> any [ ... ] */
} TypeKind;

typedef struct ZgType {
    TypeKind    kind;
    struct ZgType* base;       /* element type for arrays/dict values */
    struct ZgType* second;     /* second type for unions */
    const char* struct_name;   /* for TY_STRUCT */
    int64_t     size;          /* for TY_FIXED_ARRAY */
} ZgType;

/* ── Expression Nodes ────────────────────────────────────────────── */

typedef enum {
    EXPR_INT_LIT,
    EXPR_FLOAT_LIT,
    EXPR_STRING_LIT,
    EXPR_BOOL_LIT,
    EXPR_IDENT,
    EXPR_BINARY,
    EXPR_UNARY,
    EXPR_POSTFIX,      /* x++ / x--  (op holds "++" or "--") */
    EXPR_CALL,
    EXPR_MEMBER,
    EXPR_INDEX,
    EXPR_ASSIGN,
    EXPR_LIST_LIT,
    EXPR_ARRAY_LIT,
    EXPR_INTERP,       /* zi"..." */
    EXPR_THIS,
    EXPR_STRUCT_INIT,  /* Person(name=..., ...) */
    EXPR_NIL           /* Nil — the null literal */
} ExprKind;

typedef struct ZgExpr {
    ExprKind    kind;
    SrcLoc      loc;

    /* literals */
    int64_t     int_val;
    double      float_val;
    char*       str_val;
    int         bool_val;

    /* operators */
    char        op[4];           /* "+", "-=", "==", etc. */
    struct ZgExpr* left;
    struct ZgExpr* right;
    struct ZgExpr* operand;

    /* identifiers / members */
    char*       name;

    /* calls */
    struct ZgExpr** args;
    int         arg_count;

    /* index */
    struct ZgExpr* index;

    /* list / array literals */
    struct ZgExpr** elements;
    int         elem_count;

    /* interpolated string parts */
    struct {
        char*   text;       /* literal text segment */
        struct ZgExpr* expr; /* embedded expression (NULL if text-only) */
    }* interp_parts;
    int         interp_count;

    /* struct init */
    char**      field_names;
    struct ZgExpr** field_values;
    int         field_count;

    /* type annotation (optional, for typed contexts) */
    ZgType*     type;
} ZgExpr;

/* ── Statement Nodes ─────────────────────────────────────────────── */

typedef enum {
    STMT_VAR_DECL,
    STMT_ASSIGN,
    STMT_EXPR,
    STMT_IF,
    STMT_WHILE,
    STMT_DO_WHILE,     /* do [ ... ] while cond; */
    STMT_LOOP_RANGE,
    STMT_MATCH,
    STMT_RETURN,
    STMT_BLOCK,
    STMT_IMPORT,
    STMT_BREAK,
    STMT_CONTINUE,
    STMT_TRY           /* ztry [..] zcatch [..] zfinally [..]
                          then_block    = try body
                          else_block    = catch body (may be NULL)
                          finally_block = zfinally body (may be NULL)
                          name          = optional error-variable binding */
} StmtKind;

typedef struct ZgStmt ZgStmt;

typedef struct {
    struct {
        ZgStmt** stmts;
        int      count;
    } body;
} BlockData;

typedef struct ZgStmt {
    StmtKind     kind;
    SrcLoc       loc;

    /* var decl / assign */
    char*        name;
    ZgType*      type;
    int          is_const;     /* const declarations */
    ZgExpr*      init;
    ZgExpr*      target;
    ZgExpr*      value;

    /* if / elif / else / while / loop */
    ZgExpr*      cond;
    ZgStmt*      then_block;
    ZgStmt*      else_block;
    ZgStmt*      finally_block;   /* ztry/zcatch/zfinally */

    /* loop range */
    char*        loop_var;
    ZgType*      loop_var_type;
    char*        loop_var2;       /* second var: loop k: T, v: U in dict */
    ZgType*      loop_var_type2;
    ZgExpr*      range_start;
    ZgExpr*      range_end;

    /* match */
    ZgExpr*      match_subject;
    struct {
        ZgExpr*  pattern;
        ZgStmt*  body;
        int      is_default;
    }*           match_cases;
    int          match_case_count;
    ZgStmt*      match_default;

    /* block / body */
    ZgStmt**     stmts;
    int          stmt_count;

    /* import */
    char*        module_name;

    /* expression statement */
    ZgExpr*      expr;
} ZgStmt;

/* ── Function & Struct Declarations ──────────────────────────────── */

typedef struct {
    char*   name;
    ZgType* type;
    ZgExpr* default_val;
} FieldDef;

typedef struct ZgFunc ZgFunc;

typedef struct ZgFunc {
    char*        name;
    ZgType*      return_type;
    struct {
        char*   name;
        ZgType* type;
        ZgExpr* default_val;
    }*           params;
    int          param_count;
    ZgStmt*      body;
    SrcLoc       loc;
    int          is_method;    /* defined inside struct */
} ZgFunc;

typedef struct ZgStruct {
    char*        name;
    FieldDef*    fields;
    int          field_count;
    ZgFunc**     methods;
    int          method_count;
    SrcLoc       loc;
} ZgStruct;

/* ── Top-Level Program ───────────────────────────────────────────── */

typedef enum {
    DECL_FUNC,
    DECL_STRUCT,
    DECL_VAR,
    DECL_IMPORT,
    DECL_STMT
} DeclKind;

typedef struct {
    DeclKind     kind;
    ZgFunc*      func;
    ZgStruct*    strct;
    ZgStmt*      stmt;
    char*        import_name;
    SrcLoc       loc;
} ZgDecl;

typedef struct {
    ZgDecl**  decls;
    int       decl_count;
    Arena*    arena;
} ZgProgram;

/* ── AST Constructor Helpers ─────────────────────────────────────── */

ZgExpr*  ast_expr(Arena* a, ExprKind kind, SrcLoc loc);
ZgStmt*  ast_stmt(Arena* a, StmtKind kind, SrcLoc loc);
ZgType*  ast_type(Arena* a, TypeKind kind);
ZgFunc*  ast_func(Arena* a);
ZgStruct* ast_struct(Arena* a);
ZgDecl*  ast_decl(Arena* a, DeclKind kind);
ZgProgram* ast_program(Arena* a);

void     ast_add_arg(ZgExpr* call, ZgExpr* arg);
void     ast_add_elem(ZgExpr* list, ZgExpr* elem);
void     ast_add_stmt(ZgStmt* block, ZgStmt* stmt);
void     ast_add_decl(ZgProgram* prog, ZgDecl* decl);

#endif /* ZG_AST_H */