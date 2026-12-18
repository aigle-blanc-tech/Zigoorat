/*
 * Zigoorat Compiler — main driver
 *
 * Usage:
 *   zgc <input.zg> [options]
 *
 * Options:
 *   -o <output>     Output file (default: a.out or input without .zg)
 *   -S              Emit C source only (don't compile)
 *   -c              Compile but don't link
 *   -O0/-O2         Optimization level (passed to cc)
 *   -v              Verbose output
 *   --version       Print version
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compiler/lexer.h"
#include "compiler/parser.h"
#include "compiler/codegen.h"
#include "utils/arena.h"
#include "utils/srcdiag.h"

static const char* VERSION = "0.1.0";

/* ── Read entire file into memory ────────────────────────────────── */

static char* read_file(const char* path, size_t* out_len) {
    FILE* f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "error: cannot open '%s'\n", path);
        return NULL;
    }

    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);

    char* buf = (char*)malloc((size_t)len + 1);
    if (!buf) {
        fprintf(stderr, "error: out of memory\n");
        fclose(f);
        return NULL;
    }

    size_t read = fread(buf, 1, (size_t)len, f);
    buf[read] = '\0';
    fclose(f);

    if (out_len) *out_len = read;
    return buf;
}

/* ── Strip .zg extension and add .c ──────────────────────────────── */

static char* derive_output(const char* input, const char* ext) {
    size_t len = strlen(input);
    char* out = (char*)malloc(len + 8);
    strcpy(out, input);

    /* strip .zg if present */
    if (len > 3 && strcmp(out + len - 3, ".zg") == 0)
        out[len - 3] = '\0';

    strcat(out, ext);
    return out;
}

/* ── Import resolution: `zig name;` → stdlib/name.zg ─────────────── */

#define MAX_IMPORTS 32

static bool import_one(ZgProgram* prog, Parser* p, Arena* arena,
                       const char* name, const char** imported, int n_imported) {
    (void)p;
    char path[512];
    FILE* f = NULL;

    /* try stdlib/<name>.zg relative to cwd */
    snprintf(path, sizeof(path), "stdlib/%s.zg", name);
    f = fopen(path, "rb");

    if (!f) return false;

    /* read the file */
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* src = (char*)malloc((size_t)len + 1);
    size_t nread = fread(src, 1, (size_t)len, f);
    src[nread] = '\0';
    fclose(f);
    if ((long)nread != len) {          /* short read — treat as failure */
        free(src);
        return false;
    }

    /* parse it and splice its declarations into the program */
    Parser sub;
    parser_init(&sub, src, path, arena);
    ZgProgram* sub_prog = parser_parse_program(&sub);

    for (int i = 0; i < sub_prog->decl_count; i++) {
        ZgDecl* d = sub_prog->decls[i];
        /* libraries contribute declarations and their own imports
           (nested imports are resolved by the outer loop); top-level
           statements are ignored */
        if (d->kind == DECL_FUNC || d->kind == DECL_STRUCT ||
            d->kind == DECL_IMPORT)
            ast_add_decl(prog, d);
    }

    free(src);
    (void)imported; (void)n_imported;
    return true;
}

static void resolve_imports(ZgProgram* prog, Parser* p, Arena* arena,
                            const char* source, const char* filename) {
    const char* imported[MAX_IMPORTS];
    int n_imported = 0;

    SrcLines diag;
    srcdiag_init(&diag, source, arena);

    for (int i = 0; i < prog->decl_count; i++) {
        ZgDecl* d = prog->decls[i];
        if (d->kind != DECL_IMPORT || !d->import_name) continue;

        /* cycle / duplicate guard */
        bool seen = false;
        for (int j = 0; j < n_imported; j++)
            if (strcmp(imported[j], d->import_name) == 0) seen = true;
        if (seen) continue;
        if (n_imported < MAX_IMPORTS)
            imported[n_imported++] = d->import_name;

        if (!import_one(prog, p, arena, d->import_name, imported, n_imported)) {
            char msg[256];
            snprintf(msg, sizeof(msg),
                     "import '%s' not found — looked for stdlib/%s.zg "
                     "(relative to the working directory)",
                     d->import_name, d->import_name);
            srcdiag_report(&diag, "warning", filename,
                           d->loc.line, d->loc.col, msg, NULL, 0);
        }
    }
}

/* ── Print usage ─────────────────────────────────────────────────── */

static void print_usage(const char* prog) {
    fprintf(stderr, "Zigoorat Compiler v%s\n", VERSION);
    fprintf(stderr, "Usage: %s <input.zg> [options]\n", prog);
    fprintf(stderr, "Options:\n");
    fprintf(stderr, "  -o <file>    Output file\n");
    fprintf(stderr, "  -S           Emit C source only\n");
    fprintf(stderr, "  -O0/-O2      Optimization level\n");
    fprintf(stderr, "  -v           Verbose\n");
    fprintf(stderr, "  --version    Show version\n");
}

/* ── Main ────────────────────────────────────────────────────────── */

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0) {
        printf("zigoorat %s\n", VERSION);
        return 0;
    }

    const char* input_file = NULL;
    const char* output_file = NULL;
    const char* opt_level = "-O2";
    bool emit_c_only = false;
    bool verbose = false;

    /* Parse arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            output_file = argv[++i];
        } else if (strcmp(argv[i], "-S") == 0) {
            emit_c_only = true;
        } else if (strcmp(argv[i], "-O0") == 0 || strcmp(argv[i], "-O2") == 0) {
            opt_level = argv[i];
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = true;
        } else if (argv[i][0] != '-') {
            input_file = argv[i];
        } else {
            fprintf(stderr, "unknown option: %s\n", argv[i]);
            return 1;
        }
    }

    if (!input_file) {
        fprintf(stderr, "error: no input file\n");
        return 1;
    }

    if (verbose)
        fprintf(stderr, "zigoorat: compiling '%s'\n", input_file);

    /* ── Phase 1: Read source ────────────────────────────────────── */

    size_t src_len = 0;
    char* source = read_file(input_file, &src_len);
    if (!source) return 1;

    if (verbose)
        fprintf(stderr, "  read %zu bytes\n", src_len);

    /* ── Phase 2: Lex + Parse → AST ──────────────────────────────── */

    Arena arena;
    arena_init(&arena, 64 * 1024);

    Parser parser;
    parser_init(&parser, source, input_file, &arena);

    ZgProgram* program = parser_parse_program(&parser);

    if (parser.error_count > 0) {
        fprintf(stderr, "compilation failed with %d error(s)\n",
                parser.error_count);
        free(source);
        arena_free(&arena);
        return 1;
    }

    if (verbose)
        fprintf(stderr, "  parsed %d top-level declarations\n",
                program->decl_count);

    /* ── Phase 2b: resolve `zig name;` imports from stdlib/ ──────── */

    resolve_imports(program, &parser, &arena, source, input_file);

    if (verbose && program->decl_count > 0)
        fprintf(stderr, "  after imports: %d declarations\n",
                program->decl_count);

    /* ── Phase 3: Code Generation → C source ─────────────────────── */

    if (verbose)
        fprintf(stderr, "  starting code generation...\n");

    CodeGen cg;
    codegen_init(&cg, &arena, source, input_file);

    if (verbose)
        fprintf(stderr, "  codegen initialized, generating program...\n");

    char* c_source = codegen_program(&cg, program);

    /* Zigoorat-level codegen errors (e.g. duplicate names) */
    if (cg.errors > 0) {
        fprintf(stderr, "compilation failed with %d error(s)\n", cg.errors);
        free(source);
        free(c_source);
        arena_free(&arena);
        return 1;
    }

    if (verbose)
        fprintf(stderr, "  code generation complete\n");

    if (verbose)
        fprintf(stderr, "  generated %zu bytes of C code\n", strlen(c_source));

    /* ── Phase 4: Output ─────────────────────────────────────────── */

    if (emit_c_only) {
        /* Write C source to output file */
        char* c_file = derive_output(input_file, ".c");
        if (!output_file) output_file = c_file;

        FILE* out = fopen(output_file, "w");
        if (!out) {
            fprintf(stderr, "error: cannot write '%s'\n", output_file);
            free(source);
            free(c_source);
            arena_free(&arena);
            return 1;
        }
        fputs(c_source, out);
        fclose(out);

        if (verbose)
            fprintf(stderr, "  wrote C source to '%s'\n", output_file);

        if (zg_warnings > 0)
            fprintf(stderr, "compiled with %d warning(s)\n", zg_warnings);

        /* Don't compile further with -S */
        free(source);
        free(c_source);
        arena_free(&arena);
        return 0;
    }

    /* Write temporary C file and invoke C compiler */
    char* tmp_c = derive_output(input_file, ".zg.c");
    FILE* tmp = fopen(tmp_c, "w");
    if (!tmp) {
        fprintf(stderr, "error: cannot write temp file '%s'\n", tmp_c);
        free(source);
        free(c_source);
        arena_free(&arena);
        return 1;
    }
    fputs(c_source, tmp);
    fclose(tmp);

    if (verbose)
        fprintf(stderr, "  invoking C compiler...\n");

    /* Determine output executable name */
    char* exe_name = NULL;
    if (output_file) {
        exe_name = (char*)malloc(strlen(output_file) + 1);
        strcpy(exe_name, output_file);
    } else {
        exe_name = derive_output(input_file, "");
        /* On Windows, add .exe */
        #ifdef _WIN32
        strcat(exe_name, ".exe");
        #endif
    }

    /* Build cc command: cc <opt> <tmp.c> -lm -o <exe>
       Fall back to gcc if cc is unavailable (common on Windows). */
    char cmd[4096];
    snprintf(cmd, sizeof(cmd),
             "cc %s \"%s\" -lm -o \"%s\" 2>&1",
             opt_level, tmp_c, exe_name);

    int ret = system(cmd);
    if (ret != 0) {
        if (verbose)
            fprintf(stderr, "  cc failed, trying gcc...\n");
        snprintf(cmd, sizeof(cmd),
                 "gcc %s \"%s\" -lm -o \"%s\" 2>&1",
                 opt_level, tmp_c, exe_name);
        ret = system(cmd);
    }

    if (verbose) {
        fprintf(stderr, "  cc returned %d\n", ret);
        fprintf(stderr, "  output: '%s'\n", exe_name);
    }

    /* Report the result BEFORE releasing anything (exe_name is printed
       in the success line — freeing first was a use-after-free) */
    int ok = (ret == 0);
    if (!ok) {
        fprintf(stderr, "compilation failed\n");
    } else {
        if (zg_warnings > 0)
            fprintf(stderr, "compiled with %d warning(s)\n", zg_warnings);
        if (verbose)
            fprintf(stderr, "success: '%s'\n", exe_name);
    }

    /* Clean up temp file and free memory — single point, after all use */
    remove(tmp_c);
    free(tmp_c);
    free(exe_name);
    free(source);
    free(c_source);
    arena_free(&arena);

    return ok ? 0 : 1;
}