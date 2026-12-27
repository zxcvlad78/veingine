#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#if defined(_WIN32)
#include <malloc.h>
#endif

namespace veingine::memory {

// A matched native allocation pair, not an arena or a general allocator.
// Positive sizes need not be multiples of alignment. Valid smaller power-of-two
// alignments are promoted to the native pointer alignment. Zero/invalid or
// unrepresentable requests fail before the platform allocation is invoked.
// Only pointers obtained here (or null) may be passed to free_aligned.
inline void *allocate_aligned(size_t bytes,size_t alignment){
    if(!bytes||!alignment||(alignment&(alignment-1))||
       bytes>size_t(PTRDIFF_MAX)||alignment>size_t(PTRDIFF_MAX))return nullptr;
    if(alignment<sizeof(void *))alignment=sizeof(void *);
    if(bytes>SIZE_MAX-alignment-sizeof(void *))return nullptr;
#if defined(_WIN32)
    return _aligned_malloc(bytes,alignment);
#else
    void *result{};
    return posix_memalign(&result,alignment,bytes)==0?result:nullptr;
#endif
}
inline void free_aligned(void *ptr){
#if defined(_WIN32)
    _aligned_free(ptr);
#else
    free(ptr);
#endif
}
} // namespace veingine::memory
