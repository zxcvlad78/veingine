#include "veingine/threading/sync.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace veingine::threading {
[[noreturn]] void synchronization_failure(int error,const char *owner){
    fprintf(stderr,"veingine %s: native synchronization invariant failed (%d)\n",owner?owner:"threading",error);
    abort();
}
} // namespace veingine::threading
