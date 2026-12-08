#ifndef MESH_TEST_MMAN_H
#define MESH_TEST_MMAN_H
#include <stddef.h>
#define PROT_READ 1
#define MAP_PRIVATE 2
#define MAP_FAILED ((void *)-1)
static inline void * mmap(void * p, size_t n, int prot, int flags, int fd, long offset) {
    (void)p; (void)n; (void)prot; (void)flags; (void)fd; (void)offset; return MAP_FAILED;
}
static inline int munmap(void * p, size_t n) { (void)p; (void)n; return 0; }
#endif
