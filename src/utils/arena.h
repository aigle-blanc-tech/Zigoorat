#ifndef ZG_ARENA_H
#define ZG_ARENA_H

#include <stddef.h>

/* Arena allocator — O(1) alloc, bulk free. Eliminates malloc overhead
   for AST nodes and intermediate strings. */

typedef struct ArenaBlock {
    struct ArenaBlock* next;
    size_t             used;
    size_t             capacity;
    char               data[];
} ArenaBlock;

typedef struct {
    ArenaBlock* head;
    size_t      block_size;
} Arena;

void  arena_init(Arena* a, size_t block_size);
void* arena_alloc(Arena* a, size_t size, size_t align);
char* arena_strdup(Arena* a, const char* str);
void  arena_reset(Arena* a);
void  arena_free(Arena* a);

#endif /* ZG_ARENA_H */