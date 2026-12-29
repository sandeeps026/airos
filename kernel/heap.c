/* ============================================================================
 * AirOS - Kernel Heap Allocator (First-Fit Free List)
 * ============================================================================
 * Backs both C dynamic allocations AND Rust's `#[global_allocator]` (`Vec`,
 * `String`, `Box`, etc.)! Simple, readable, coalescing free-list design.
 *
 * Each allocation stores a tiny header right before the returned pointer so
 * `kfree(ptr)` handles arbitrary alignment safely by saving the block header
 * pointer immediately before `ptr`.
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

typedef struct HeapBlock {
    size_t size;              /* Usable payload bytes after this header */
    bool   is_free;
    struct HeapBlock *next;
} HeapBlock;

/* Header back-pointer placed right before aligned user pointers */
typedef struct {
    HeapBlock *block;
    uint64_t   magic;
} AllocTag;

#define ALLOC_TAG_MAGIC 0xA1B2C3D4E5F60718ULL

static HeapBlock *head = NULL;
static size_t     total_bytes = 0;
static size_t     used_bytes  = 0;
static size_t     alloc_count = 0;

void heap_init(uint64_t start_addr, size_t size_bytes) {
    /* Align start to 16 bytes */
    uint64_t aligned = (start_addr + 15ULL) & ~15ULL;
    size_bytes -= (size_t)(aligned - start_addr);

    head = (HeapBlock *)(uintptr_t)aligned;
    head->size    = size_bytes - sizeof(HeapBlock);
    head->is_free = true;
    head->next    = NULL;

    total_bytes = head->size;
    used_bytes  = 0;
    alloc_count = 0;
}

static size_t align_up(size_t val, size_t align) {
    return (val + align - 1) & ~(align - 1);
}

void *kmalloc(size_t size, size_t align) {
    uint64_t flags = irq_save();
    if (size == 0) size = 1;
    if (align < 8) align = 8;

    /* Reserve extra room for alignment padding + AllocTag right before payload */
    size_t needed = sizeof(AllocTag) + (align - 1) + align_up(size, 8);

    HeapBlock *curr = head;
    while (curr) {
        if (curr->is_free && curr->size >= needed) {
            /* Split block if remaining space is big enough for a new header + 32B */
            if (curr->size >= needed + sizeof(HeapBlock) + 32) {
                uint8_t *split_addr = (uint8_t *)curr + sizeof(HeapBlock) + needed;
                HeapBlock *rem = (HeapBlock *)split_addr;
                rem->size    = curr->size - needed - sizeof(HeapBlock);
                rem->is_free = true;
                rem->next    = curr->next;

                curr->size = needed;
                curr->next = rem;
            }

            curr->is_free = false;
            used_bytes += curr->size;
            alloc_count++;

            uintptr_t raw = (uintptr_t)curr + sizeof(HeapBlock) + sizeof(AllocTag);
            uintptr_t usr = (raw + align - 1) & ~(uintptr_t)(align - 1);

            AllocTag *tag = (AllocTag *)(usr - sizeof(AllocTag));
            tag->block = curr;
            tag->magic = ALLOC_TAG_MAGIC;

            irq_restore(flags);
            return (void *)usr;
        }
        curr = curr->next;
    }

    irq_restore(flags);
    return NULL; /* Out of heap memory */
}

void kfree(void *ptr) {
    if (!ptr) return;
    uint64_t flags = irq_save();

    AllocTag *tag = (AllocTag *)((uintptr_t)ptr - sizeof(AllocTag));
    if (tag->magic != ALLOC_TAG_MAGIC) {
        irq_restore(flags);
        return; /* Ignore invalid free */
    }
    HeapBlock *block = tag->block;
    tag->magic = 0;

    if (!block->is_free) {
        block->is_free = true;
        used_bytes -= block->size;
        if (alloc_count > 0) alloc_count--;
    }

    /* Coalesce adjacent free blocks to prevent fragmentation */
    HeapBlock *curr = head;
    while (curr && curr->next) {
        if (curr->is_free && curr->next->is_free) {
            curr->size += sizeof(HeapBlock) + curr->next->size;
            curr->next  = curr->next->next;
        } else {
            curr = curr->next;
        }
    }
    irq_restore(flags);
}

size_t heap_total_bytes(void) { return total_bytes; }
size_t heap_used_bytes(void)  { return used_bytes; }
size_t heap_free_bytes(void)  { return total_bytes > used_bytes ? total_bytes - used_bytes : 0; }
size_t heap_alloc_count(void) { return alloc_count; }
