#include "veingine/assets/server.hpp"
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace veingine::assets;

namespace {
enum Failure { None, Allocate, Mutex, Condition, Thread, FailureCount };
size_t calls[FailureCount]{};
size_t fail_at{};
Failure failed;
size_t attempts{};
size_t live_threads{}, live_mutexes{}, live_conditions{};
bool armed{};
unsigned fail_join_countdown{};

void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "AssetServer create failure: %s (step %zu)\n", label, fail_at);
        exit(1);
    }
}
bool inject(Failure kind) {
    if (!armed)
        return false;
    ++calls[kind];
    if (++attempts != fail_at)
        return false;
    failed = kind;
    return true;
}
size_t fd_count() {
    DIR *dir = opendir("/proc/self/fd");
    check(dir != nullptr, "inspect open file descriptors");
    size_t count = 0;
    while (readdir(dir))
        ++count;
    check(closedir(dir) == 0, "close descriptor listing");
    return count;
}
AssetError decode(const AssetInput &src, AssetArena *arena, void *, void **out) {
    if (src.size != 1)
        return {ASSET_DECODE, 0};
    auto *value = static_cast<uint8_t *>(asset_allocate(arena, sizeof(uint8_t), alignof(uint8_t)));
    if (!value)
        return {asset_allocation_status(arena), 0};
    *value = src.bytes[0];
    *out = value;
    return {ASSET_OK, 0};
}
} // namespace

// These wrappers are linked only into this regression executable. No fault
// injection hooks or alternate allocation paths enter the production library.
extern "C" {
void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
int __real_pthread_mutex_init(pthread_mutex_t *, const pthread_mutexattr_t *);
int __real_pthread_mutex_destroy(pthread_mutex_t *);
int __real_pthread_cond_init(pthread_cond_t *, const pthread_condattr_t *);
int __real_pthread_cond_destroy(pthread_cond_t *);
int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
int __real_pthread_join(pthread_t, void **);

void *__wrap_malloc(size_t size) {
    if (!inject(Allocate))
        return __real_malloc(size);
    errno = ENOMEM;
    return nullptr;
}
void *__wrap_calloc(size_t count, size_t size) {
    if (!inject(Allocate))
        return __real_calloc(count, size);
    errno = ENOMEM;
    return nullptr;
}
int __wrap_pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr) {
    if (inject(Mutex))
        return EAGAIN;
    const int result = __real_pthread_mutex_init(mutex, attr);
    if (!result)
        ++live_mutexes;
    return result;
}
int __wrap_pthread_mutex_destroy(pthread_mutex_t *mutex) {
    const int result = __real_pthread_mutex_destroy(mutex);
    check(!result && live_mutexes, "destroy initialized mutex exactly once");
    --live_mutexes;
    return result;
}
int __wrap_pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr) {
    if (inject(Condition))
        return EAGAIN;
    const int result = __real_pthread_cond_init(cond, attr);
    if (!result)
        ++live_conditions;
    return result;
}
int __wrap_pthread_cond_destroy(pthread_cond_t *cond) {
    const int result = __real_pthread_cond_destroy(cond);
    check(!result && live_conditions, "destroy initialized condition variable exactly once");
    --live_conditions;
    return result;
}
int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg) {
    if (inject(Thread))
        return EAGAIN;
    const int result = __real_pthread_create(thread, attr, start, arg);
    if (!result)
        ++live_threads;
    return result;
}
int __wrap_pthread_join(pthread_t thread, void **result_ptr) {
    if(fail_join_countdown&&--fail_join_countdown==0)return EAGAIN;
    const int result = __real_pthread_join(thread, result_ptr);
    check(!result && live_threads, "join started worker exactly once");
    --live_threads;
    return result;
}
}

static void destroy_must_not_run(void *,void *){_exit(5);}
static void rejected_join(const AssetConfig &config,size_t acquisition_count,bool during_create){
    const pid_t child=fork();check(child>=0,"fork join invariant negative control");
    if(!child){
        const rlimit no_core{0,0};if(setrlimit(RLIMIT_CORE,&no_core))_exit(3);
        if(during_create){
            // The final acquired resource is the third worker. The two
            // already started workers cannot be released on a failed join.
            attempts=0;failed=None;fail_at=acquisition_count;armed=true;fail_join_countdown=1;
            asset_server_create(config);_exit(2);
        }
        auto *s=asset_server_create(config);if(!s)_exit(3);
        AssetTypeId type{};AssetHandle handle{};const uint8_t input=42;
        if(asset_register(s,{decode,nullptr,destroy_must_not_run,nullptr},&type)!=ASSET_OK||
           asset_request_memory(s,type,"join-invariant",0,&input,sizeof(input),&handle)!=ASSET_OK)_exit(3);
        while(asset_stats(s).pending){asset_pump(s,config.max_pending);usleep(100);}
        if(!asset_get(s,handle,type))_exit(3);
        fail_join_countdown=1;
        // If destroy ignored join error it would reach the sentinel resident
        // callback (exit5), even though worker exit was not proven.
        asset_server_destroy(s);_exit(2);
    }
    int status{};check(waitpid(child,&status,0)==child&&WIFSIGNALED(status)&&WTERMSIG(status)==SIGABRT,
        "unproven worker join must fail-stop before freeing or destroying resources");
}
static void acquisition_failures(const AssetConfig &config) {
    attempts=0;fail_at=0;failed=None;
    for(auto &count:calls)count=0;
    const size_t initial_fds = fd_count();
    size_t covered[FailureCount]{};
    // Zero disables failure. Establish actual count, then fail each observed
    // acquisition in turn; every run must fully unwind its partial state.
    armed = true;
    auto *baseline = asset_server_create(config);
    armed = false;
    check(baseline != nullptr, "baseline create");
    asset_server_destroy(baseline);
    const size_t total = attempts;
    check(calls[Allocate] > 1 && calls[Mutex] && calls[Condition] && calls[Thread] == config.worker_count,
          "all allocation and synchronization paths exercised");
    size_t expected[FailureCount]{};
    for (size_t i = 0; i < FailureCount; ++i)
        expected[i] = calls[i];

    for (fail_at = 1; fail_at <= total; ++fail_at) {
        attempts = 0;
        failed = None;
        armed = true;
        auto *s = asset_server_create(config);
        armed = false;
        check(!s && failed != None, "injected acquisition failure rejects create");
        ++covered[failed];
        check(!live_threads && !live_mutexes && !live_conditions,
              "unwind all acquired synchronization state");
        check(initial_fds == fd_count(), "unwind root descriptor");

        // Retry immediately without injection and exercise real decode->pump
        // rather than merely checking that a new pointer was allocated.
        s = asset_server_create(config);
        check(s != nullptr && live_threads == config.worker_count, "retry creates all workers");
        AssetTypeId type{};
        AssetHandle handle{};
        const uint8_t input = 42;
        check(asset_register(s, {decode, nullptr, nullptr, nullptr}, &type) == ASSET_OK,
              "register retry loader");
        check(asset_request_memory(s, type, "retry", 0, &input, sizeof(input), &handle) == ASSET_OK,
              "request retry resource");
        while (asset_stats(s).pending) {
            asset_pump(s, config.max_pending);
            usleep(100);
        }
        const auto *value = static_cast<const uint8_t *>(asset_get(s, handle, type));
        check(value && *value == input, "retry worker publishes decoded value");
        check(asset_release(s, handle) == ASSET_OK, "release retry asset");
        asset_server_destroy(s);
        check(!live_threads && !live_mutexes && !live_conditions && initial_fds == fd_count(),
              "retry destroys all resources");
    }
    for (size_t i = 1; i < FailureCount; ++i)
        check(covered[i] == expected[i], "every observed acquisition failed deterministically");
    rejected_join(config,total,true);
    rejected_join(config,total,false);
    printf("AssetServer create cleanup (watch capacity %u): %zu allocation, %zu mutex, %zu condition, %zu worker failures; all "
           "retries passed\n",
           config.max_watches,covered[Allocate], covered[Mutex], covered[Condition], covered[Thread]);
}

int main(){
    char root[]="/tmp/veingine-assets-failure-XXXXXX";
    check(mkdtemp(root)!=nullptr,"create root directory");
    AssetConfig config{root,32,4,4,3,256,4096,1024*1024,256};
    acquisition_failures(config);
    config.max_watches=8;
    acquisition_failures(config);
    check(rmdir(root)==0,"remove temporary root directory");
}
