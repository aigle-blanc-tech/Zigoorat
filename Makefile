# Zigoorat Compiler — Build System
#
# Targets:
#   make          — Build the compiler (zgc)
#   make test     — Compile & run the test suite
#   make clean    — Remove build artifacts

CC      = cc
CFLAGS  = -std=c11 -Wall -Wextra -O2 -Isrc
LDFLAGS = -lm

# Source files
SRCS = src/main.c \
       src/utils/arena.c \
       src/utils/buf.c \
       src/utils/srcdiag.c \
       src/compiler/ast.c \
       src/compiler/lexer.c \
       src/compiler/parser.c \
       src/compiler/symbols.c \
       src/compiler/codegen.c

OBJS = $(SRCS:.c=.o)

# Platform detection
ifeq ($(OS),Windows_NT)
    EXE_EXT = .exe
    ZGC     = zgc$(EXE_EXT)
    RM      = del /Q
else
    EXE_EXT =
    ZGC     = zgc
    RM      = rm -f
endif

TARGET = $(ZGC)

TESTS = tests/test_basic.zg tests/test_loop.zg tests/test_features.zg \
        tests/test_control.zg tests/test_advanced.zg tests/test_error.zg \
        tests/test_any.zg tests/test_dict.zg tests/test_iter.zg \
        tests/test_kv.zg tests/test_nesting.zg tests/test_dynamic.zg \
        tests/test_comment.zg tests/test_import.zg tests/test_patterns.zg \
        tests/test_struct.zg

# ── Build compiler ─────────────────────────────────────────────────

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $(TARGET) $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

# ── Dependencies (header files) ────────────────────────────────────

src/main.o: src/main.c src/compiler/lexer.h src/compiler/parser.h src/compiler/codegen.h src/utils/arena.h src/utils/srcdiag.h
src/compiler/ast.o: src/compiler/ast.c src/compiler/ast.h src/utils/arena.h
src/compiler/lexer.o: src/compiler/lexer.c src/compiler/lexer.h src/compiler/ast.h src/utils/arena.h src/utils/srcdiag.h
src/compiler/parser.o: src/compiler/parser.c src/compiler/parser.h src/compiler/ast.h src/compiler/lexer.h src/utils/srcdiag.h
src/compiler/symbols.o: src/compiler/symbols.c src/compiler/symbols.h src/compiler/ast.h
src/compiler/codegen.o: src/compiler/codegen.c src/compiler/codegen.h src/compiler/ast.h src/compiler/symbols.h src/utils/buf.h src/utils/srcdiag.h
src/utils/arena.o: src/utils/arena.c src/utils/arena.h
src/utils/buf.o: src/utils/buf.c src/utils/buf.h
src/utils/srcdiag.o: src/utils/srcdiag.c src/utils/srcdiag.h src/utils/arena.h

# ── Test ───────────────────────────────────────────────────────────

test: $(TARGET)
	@echo "=== Zigoorat test suite ==="
	@for t in $(TESTS); do \
		echo "--- $$t"; \
		./$(TARGET) $$t -o $$t$(EXE_EXT) || exit 1; \
		./$$t$(EXE_EXT) || exit 1; \
	done
	@echo "=== All tests passed ==="

# ── Clean ──────────────────────────────────────────────────────────

clean:
ifdef OS
	if exist $(OBJS) del /Q $(OBJS)
	if exist tests\*.exe del /Q tests\*.exe
	if exist tests\*.c del /Q tests\*.c
else
	rm -f $(OBJS) tests/*.exe tests/*.c
endif