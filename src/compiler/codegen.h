#ifndef ZG_CODEGEN_H
#define ZG_CODEGEN_H

#include "ast.h"
#include "symbols.h"
#include "utils/buf.h"
#include "utils/srcdiag.h"
#include <stdbool.h>

/* Code generator state */
typedef struct {
    Buf          out;          /* output C source */
    SymbolTable  symtab;
    Arena*       arena;
    int          indent;
    int          temp_count;
    int          label_count;
    const char*  current_func; /* name of function being generated */
    ZgStruct*    current_struct; /* struct whose method we're emitting */
    bool         self_is_ptr;    /* methods: self is S* ; _init: self is S value */
    bool         in_struct_method;
    bool         ret_is_any;     /* current function returns 'any' → box returns */
    SrcLines     diag;           /* stored source lines for warnings */
    const char*  filename;       /* for diagnostic headers */
    int          errors;         /* Zigoorat-level errors (dup names, …) */
} CodeGen;

/* Public API */
void  codegen_init(CodeGen* cg, Arena* arena,
                   const char* source, const char* filename);
char* codegen_program(CodeGen* cg, ZgProgram* prog);

/* Internal visitors (exposed for modular passes) */
void  cg_gen_expr(CodeGen* cg, ZgExpr* expr);
void  cg_gen_stmt(CodeGen* cg, ZgStmt* stmt);
void  cg_gen_func(CodeGen* cg, ZgFunc* fn);
void  cg_gen_struct(CodeGen* cg, ZgStruct* s);
const char* cg_type_name(ZgType* t);
int   cg_new_temp(CodeGen* cg);
int   cg_new_label(CodeGen* cg);

#endif /* ZG_CODEGEN_H */