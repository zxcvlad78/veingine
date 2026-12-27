# Portability audit — 2026-12-24

Read-only review of exact1002 Linux candidate. Native Windows/macOS compilers and runners absent from this Cloud host; neither the OS build nor execution has been demonstrated. GCC14 Linux is the verified baseline. This is a staged migration, not a compatibility declaration.

## Later progress

V213 consolidates item 2's native aligned allocation/free call sites into the
leaf `veingine::memory` pair. Linux regressions and sanitizer coverage verify
the matched ownership paths; the Windows branch follows the native CRT pair
but is not a native Windows runtime validation. The other platform work listed
below remains subject to its own evidence.

V236 implements item 1's native Windows QPC clock in `modules/loop`, keeping
original POSIX absolute/relative backends and the existing driver ABI.
Official [QPC documentation](https://learn.microsoft.com/en-us/windows/win32/sysinfo/acquiring-high-resolution-time-stamps)
confirms frequency is fixed per boot. Exact conversion retains nanosecond
floor and checks overflow before storing; relative waitable timer conversion
rounds up in 100ns units ([SetWaitableTimer](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-setwaitabletimer)).
The high-resolution flag is optional on Windows 10 1803+
([CreateWaitableTimerExW](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-createwaitabletimerexw));
ordinary fallback rechecks the same monotonic absolute deadline and may
oversleep. Windows relative timers may exclude suspended time, so resume
is not an exact-latency guarantee. Per-sleep handle explicitly closed in all
return paths, no global timer-resolution change. Linux actual standalone
Release/ASan/UBSan3/3 each, aggregate CPU68/68, native MinGW x64 cross-build
of both test executables with real Win32 imports. Wine10 failed before test
startup and also on `cmd /c ver`; not a Windows native runtime test.
Scoped `.github/workflows/loop.yml` prepares actual runner checks on
Ubuntu24.04, Windows2025, macOS15 after an authorized push; none run yet.
Other native platform dependencies remain open.

V237 starts item 5: independent `threading` module with native POSIX
pthread and Windows `_beginthreadex`/SRW/condition primitives; jobs uses
its private dependency and preserves public dispatch semantics. Actual
native creation/join, mutex, condition and lifecycle tests on Linux,
real Windows x64 MinGW PE cross-build, no native Windows execution claim.
`threading`/`jobs` added to the native three-OS CI matrix, pending the next
authorized push. See [threading](threading.md) and [jobs](jobs.md).
V238 migrates actual AssetServer worker handles, owner identity and native
mutex/condition lifecycle to shared threading, including checked join before
consuming raw owning-server teardown and partial startup rollback. Existing
callback-exception/resource consumption semantics retained. Linux standalone
12/12 Release, ASan/UBSan and TSan, root69/69 Werror and ASan/UBSan. Shared
invariant diagnostic is now used by jobs/assets. AssetServer native Windows
file confinement/atomics and script/tools remaining POSIX threading, native
file/socket dependencies are not yet ported.
V239: native LuaJIT VM and ECSDB session identity migrated to shared
ThreadId, actual independent Linux tests plus MinGW COFF compilation. The optional managed host process mutex, tools worker
lifecycle, portable atomics and native build/runtime verification remain.

V240 begins portable atomics: lock-free aligned uint64_t relaxed load/strong
CAS, native Windows Interlocked with documented stronger ordering, common
non-wrapping process-local ID allocator. Assets/audio/level/session/map
share the allocator with separate owner counters. Other widths, reference
counts and acquire/release publication are not automatically equivalent.

V241 moves AssetServer production payload accounting and cancellation
publication to shared native atomic operations. Linux actual standalone
and TSan pass with unchanged x64 Work/server sizes. The confined filesystem
API remains independent; full Windows asset link and native OS tests remain.

V242 migrates Fog scratch publication and TLS context reference counters
to shared native atomics; actual Fog/TLS/atomic TSan passes, and MinGW
threading test cross-build verified. No TLS protocol or authorization
change, no full Windows socket/TLS/runtime claim. Native workflow requires
nonzero tests; verify runners and results against the actual pushed SHA.

V243 eliminates direct native thread/atomics from PathPicker and Viewer
package jobs, with checked consuming join and one handle-state truth.
Actual tool tests, join/start fault controls, TSan and SDL/Mesa Viewer
suite pass. Directory traversal and filesystem operations still require
their own native port; no Windows/macOS tool runtime claim.

V244 migrates the .NET process runtime mutex to the shared constinit
native static initializer, checked acquire/release and actual CLR
concurrent-owner tests. Actual Linux managed and sanitizer tests, MinGW
static mutex PE and managed source COFF pass; Windows/macOS hostfxr
link/runtime remain unverified.

V245 migrates the Jolt SDK process runtime to the same static native
mutex with checked acquisition and consuming teardown. Real native
concurrent worlds, optional aggregate Werror/ASan/UBSan and physical
demonstrations pass. Production consumers outside the threading module
no longer directly use pthread or GNU atomic operations in the audited
engine/tools/game source paths. Native filesystem and socket work and
actual Windows/macOS runtime remain open; no broad compatibility claim.

## Ordered changes

1. **Clock (`modules/loop`)**: existing `loop_monotonic_now` and `loop_sleep_until` API, `src/clock_posix.cpp`, `CMakeLists.txt`, `include/veingine/loop/clock.hpp`, `tests/loop_test.cpp`. Keep integer nanoseconds, overflow checking, elapsed deadlines and no cumulative drift. Windows QPC and waitable timer/recheck; test conversion arithmetic on Linux, and actual deadline/interrupt behavior on respective platforms. Preserve native POSIX absolute clock_nanosleep and relative fallback used by macOS, with tests. No SDL dependency on the dedicated server.
2. **Aligned buffers**: `modules/ecs/src/detail.hpp`, `net/src/replication.cpp`, `ecsdb/src/database.cpp`, `schema/src/schema.cpp`, `rpc/src/typed.cpp`, `console/src/console.cpp`, `level/src/document.cpp`, `level/src/document_codec.cpp` use `posix_memalign` paired with `free`. Provide one matched allocation/free boundary only where necessary; preserve requested alignment, zero-size rules, allocator-failure injection (`ecs/tests/required_test.cpp`), ownership and integer bounds. No allocator duplication or hidden per-entity allocations. Test alignment, zero, overflow, injected failure and lifecycle with sanitizers before using Windows allocator pair.
3. **Socket transport (`net`, `session`)**: `net/include/veingine/net/socket.hpp` leaks int fd, sockaddr_storage and socklen_t. `net/src/net.cpp` native nonblocking/poll, TLS `net/src/tls.cpp` and `session/src/session.cpp` native descriptor/error assumptions. Separate native handle ownership, connect SO_ERROR, normalized admission classification (no OS constants in Session), no framing/RPC duplication. Windows SOCKET width/INVALID_SOCKET/WSA lifetime, closesocket/WSAPoll/ioctlsocket; POSIX accept4 fallback with CLOEXEC/nonblocking, macOS SO_NOSIGPIPE. Preserve partial scatter sends, UDP truncation, EINTR/deadline, half-close, backpressure, TLS certificate validation and no downgrade. Native platform tests with existing network and TLS negative cases.
4. **Files (`assets` and consumers)**: `assets/src/file.cpp,internal.hpp,catalog.cpp,server.cpp,worker.cpp,pack.cpp,pcm.cpp`, `assets/file.hpp`, `tools/path_picker/directory.cpp`, `tools/vngpck/operations.cpp`, `examples/veinbash/src/client/app/save_slots.cpp`. Linux O_PATH pin/fstat/procfd reopen, openat2 beneath/no symlink/no magiclink, CLOEXEC, atomic renameat2 NOREPLACE and fsync. Maintain distinct chosen-path vs confined root semantics, same-inode reads plus mtime/ctime ns (mac st_mtimespec/st_ctimespec), no clobber and atomic directory publication. Shared handle-based file operations should replace duplicate native logic, not filesystem restrictions. No check-then-rename, realpath/fopen fallback or symlink reintroduction. Consumers: `schema/src/schema.cpp`, `level/src/document_codec.cpp`, `match/match_save.cpp`, `editor/theme.cpp`. Regression pinned/inode/FIFO races, root traversal/catalog symlinks, picker no side effect, package corruption/save, create-only atomic publish. Fail closed if guarantees unavailable.
5. **Threading**: pthread usage in jobs, assets worker/server, script, path picker and Viewer package job. Join/cancel/lifetime and release/acquire publication must remain correct; no detached worker. GCC/Clang intrinsics vs MSVC `__atomic_*` used by assets, audio, level, TLS, script, session, fog/map and tools. Keep existing ECS/job budget, no mandatory STL dependency. Prove real parallel tests and sanitizer where supported.
6. **Build/deps/OS execution**: platform/audio/script currently depend on pkg-config SDL3/LuaJIT. Use canonical CMake imported targets where available, same dependency versions and pkg-config fallback; preserve Freetype/OpenGL/GLEW/OpenSSL existing targets, compiler-specific flags/tests, portable test process launch. macOS OpenGL3.3 core needs forward-compatible context; existing GLSL330. Dedicated `server/src/main.cpp` SIGINT/SIGTERM orderly stop/save needs Windows console control with atomic shutdown. First verify genuinely headless native server (no graphics/audio libraries), then client actual GL/audio and asset packaging. Cross-build is not execution proof. Native Linux/Windows/macOS build and test runners are separate remaining milestones; no claims until verified.
