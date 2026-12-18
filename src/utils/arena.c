#include "arena.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>

#define ARENA_DEFAULT_BLOCK (64 * 1024)  /* 64 KB */

void arena_init(Arena* a, size_t block_size) {
    a->head       = NULL;
    a->block_size = block_size ? block_size : ARENA_DEFAULT_BLOCK;
}

static ArenaBlock* arena_new_block(Arena* a, size_t needed) {
    size_t cap = a->block_size;
    if (needed > cap) cap = needed;
    /* round up to 16 bytes for alignment */
    cap = (cap + 15) & ~(size_t)15;

    ArenaBlock* b = (ArenaBlock*)malloc(sizeof(ArenaBlock) + cap);
    if (!b) { fprintf(stderr, "arena: out of memory\n"); exit(1); }
    b->next     = a->head;
    b->used     = 0;
    b->capacity = cap;
    a->head     = b;
    return b;
}

void* arena_alloc(Arena* a, size_t size, size_t align) {
    if (align < sizeof(void*)) align = sizeof(void*);
    size_t size_aligned = (size + align - 1) & ~(align - 1);

    ArenaBlock* b = a->head;
    if (!b || b->used + size_aligned > b->capacity)
        b = arena_new_block(a, size_aligned);

    /* align pointer within current block */
    uintptr_t raw = (uintptr_t)(b->data + b->used);
    uintptr_t aligned_ptr = (raw + align - 1) & ~(uintptr_t)(align - 1);
    size_t    pad = (size_t)(aligned_ptr - raw);

    void* ptr = (void*)(b->data + b->used + pad);
    b->used += pad + size_aligned;
    return ptr;
}

char* arena_strdup(Arena* a, const char* str) {
    size_t len = strlen(str) + 1;
    char*  dst = (char*)arena_alloc(a, len, 1);
    memcpy(dst, str, len);
    return dst;
}

void arena_reset(Arena* a) {
    ArenaBlock* b = a->head;
    while (b) {
        ArenaBlock* next = b->next;
        free(b);
        b = next;
    }
    a->head = NULL;
}

void arena_free(Arena* a) {
    arena_reset(a);
}