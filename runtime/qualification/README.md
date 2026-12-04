# Native-service stack qualification (DESIGN §§6, 7.4 / A28)

A production `agentlang-host` loads a cell only if a record written by `check.py` qualifies **this executable and the shared objects loaded now**. The record must give every native service a finite stack bound proven from machine code, within **H = 256 KiB**; the guard's dispatch to the first wrapper must fit **F = 256 KiB**. Otherwise the host exits 1 with `E_TARGET_UNSUPPORTED` before loading a DSO, creating a socket, starting a cell thread or running an extension. `--print-platform` always works.

| `details.reason` | Meaning |
|---|---|
| `native_stack_unqualified` | No record next to the executable (`<exe>.profile`). |
| `profile_mismatch` | The record names another host build ID, or a loaded object (by basename and build ID) differs, is missing or is extra. |
| `profile_incomplete` | A service this host offers has no bound, or the record lists an unknown service. |
| `profile_over_budget` | A bound exceeds its limit, or the record was checked against another H. |
| `profile_malformed` | Unknown format or unreadable line. |
| `profile_binding` | `memcpy`, `memmove`, `memset`, `memcmp` or `__stack_chk_fail` does not resolve, in the global scope, to the host's qualified definition. |

There is no compiled-in bound and no override. `profile.c` holds only the admission check.

## Admitted profiles

SysV AMD64 Linux, glibc 2.44 (Arch), `-std=c17 -O2 -pthread -Wl,-z,now -Wl,--build-id=sha1`, uninstrumented:

| Profile | Host build ID (reproducible) | Largest service | `dispatch` (≤ F) |
|---|---|---:|---:|
| GCC 16.2.1 release | `71ef1575865820de63263496843cc6d75a12aada` | `dispatch_trap` 656 B | 560 B |
| Clang 23.1.3 release | `f9bfa0a736da01061a1d3253d432e457d606837d` | `dispatch_trap` 592 B | 496 B |

Loaded objects pinned by both records: libc `d320029ad1a23be2f4bce117fd321cbd23a2014b`, libm `0bfcc0196d8a6c5c136f692de4532583239a5dae`, loader `c609e8ec75de304410d3c69f79d96c7bd4d4fdf8`. These IDs pin the evidence; they are not an allow-list. A rebuild with other code or flags, or an upgraded shared object, has another build ID, so it is refused until `make` requalifies it.

ASan+UBSan (`make asan`: the flags above plus `-fsanitize=address,undefined -fno-omit-frame-pointer -g -O1`), qualified separately (see [Sanitizer profiles](#sanitizer-profiles)):

| Profile | Host build ID | Largest service | `dispatch` (≤ F) |
|---|---|---:|---:|
| GCC 16.2.1 ASan+UBSan | per checkout | `dispatch_trap` 560 B | 576 B |
| Clang 23.1.3 ASan+UBSan | per checkout | `dispatch_trap` 512 B | 528 B |

The debug information of a sanitizer build carries the absolute source directory, so its build ID differs per checkout; `make asan` qualifies the build it made. The GCC record also pins `libasan.so.8` `b8a42410…`, `libubsan.so.1` `92c7a5e3…`, `libstdc++.so.6` `5b8d3de4…` and `libgcc_s.so.1` `af196b6b…`; Clang links its sanitizer runtime into the executable and loads `libresolv.so.2` and `libgcc_s.so.1`. A sanitizer record never admits a release binary, nor the reverse: each names its own host build.

## How a profile is qualified

`make -C runtime` links the host and then runs:

```sh
python3 qualification/check.py --host build/agentlang-host --record build/agentlang-host.profile \
    > build/agentlang-host.evidence.json
```

`make asan` does the same for `build/asan/agentlang-host`. If the checker rejects the host, the build still succeeds. The record is then absent, so the host refuses cells, and `make test` checks that refusal instead of the positive tests. `make test` prints which case applies. To regenerate the evidence for all four profiles from clean builds, run `LC_ALL=C python3 qualification/check.py` with no arguments; it exits 1 if any of them is unsupported. Run it on a trusted build machine, because it executes `ldd` and `--print-platform`.

### Services

The roots are:

- every function of the `al_host_api_t` table as `host.c` wires it (`trap`, `safepoint`, `arena_*`);
- every platform import;
- the compiler services a generated object may call directly;
- the dispatcher. `dispatch` runs from `al_guard_run`'s sampled frame (its `%rbp`, the `__builtin_frame_address`) through `call_init`/`call_step`/`call_inv`/`call_migrate`/`call_destroy` (and the store's `store_call_init`, init on a restart without `--restore`) to the entry of the cell's wrapper. `dispatch_trap` covers the trap that the dispatcher's own stack check can take.

`check.py` also scans `src/*.c` for the entries passed to `al_host_run_guarded`/`invoke`/`al_guard_run`. Any entry not in `DISPATCH` is an unknown edge and rejects the profile.

### Bound from machine code

`check.py` disassembles the final executable and every object that `ldd` lists. It then interprets `%rsp` (and `%rbp`, while it is a frame pointer) abstractly over every path of each service:

- It models `push`/`pop`, `call`/`ret`, `leave`, `sub|add $imm,%rsp`, `lea d(%rsp|%rbp),%rsp` and `mov %rbp,%rsp`. A call costs its return address plus the callee's bound.
- A direct jump continues at the same depth, including tail calls and `.cold` parts. A jump into another object is a tail call and must happen at depth 0.
- PLT calls are resolved the way the dynamic linker resolves them: the executable first, then the libraries in load order; in each object the requested symbol version or a definition without a version. The latter is how an interposer binds, for example a sanitizer runtime's `mmap`.
- Every function is charged the full 128 B red zone below its deepest `%rsp`. Every memory operand addressed from the stack counts against that same physical bound, whichever register it names: a `d(%rsp)` operand starts `-d` bytes below `%rsp`, and a `d(%rbp)` operand, while `%rbp` is a frame pointer at a known depth, starts at that depth minus `d`. An operand that starts more than 128 B below the current `%rsp` is rejected, for example a local read through `%rbp` after its frame was released. This includes `lea`, whose address the code may use later.
- `%rbp` is a frame pointer at a known depth after `mov %rsp,%rbp`, `lea d(%rsp),%rbp`, `lea d(%rbp),%rbp` or `add|sub $imm,%rbp` on a known depth. After `pop %rbp`, or a load or copy from another register, it holds no stack address of this function (the caller's value or data) and its operands are not stack accesses.

No bound (`null`, never zero) results from any of the following:

- an indirect call or jump;
- an IFUNC or IRELATIVE target;
- a cycle, or a depth that does not converge;
- any other write to `%rsp`, or an unmodelled implicit stack instruction (`enter`, `int`, …);
- a `ret` with bytes left on the stack;
- a stack address whose lowest byte cannot be proven: an index register with a `%rsp` or frame-pointer base, a frame pointer used as an index, a partial-width `%esp`/`%ebp` base, or a frame pointer derived from the stack by any other computation (`and $-32,%rbp`, `lea (%rsp,%rax),%rbp`, …), which also cannot restore `%rsp`;
- an unresolved import, or code that falls off the end of a section.

Compiler `.su` files are not used.

To make every service boundable, the cell-reachable paths no longer reach unboundable code:

| Path | Now |
|---|---|
| Log `str`/`i64`/`f64` | Appends a typed record to a 64 KiB thread-local buffer. `al_host_run_guarded` formats the records and delivers them to the sink after every activation, whatever its outcome (DESIGN §8.5, A39). After the first record that does not fit, the rest of the activation's records are dropped too; the delivered prefix is followed by one loss line. |
| Clock | Reads a published `CLOCK_MONOTONIC` value; no vDSO on the cell stack. It is refreshed before each activation and at each watchdog wake while the activation runs: every ≤ 1 ms once the watchdog has seen the activation, which takes up to one idle period (≤ 10 ms). |
| `floor`/`ceil` | Pure C on the IEEE representation. `sqrt` compiles to `sqrtss`/`sqrtsd` (`-fno-math-errno`). |
| Domain allocator | Each block is its own anonymous mapping: only libc `mmap`/`munmap`, which are bounded from libc's machine code. |
| `memcpy`, `memmove`, `memset`, `memcmp`, `__stack_chk_fail` | Defined and exported by the host (`services.c`, `exports.list`). Bundles bind to them, not to libc IFUNC choices. A smashed canary in a guarded activation is a tier-2 SIGABRT fault of that activation. |
| Dispatcher | Its stack check calls `al_guard_trap` directly. One entry function per descriptor function replaces the `switch`, whose jump table hid the edge into the cell. |
| Trap | `al_guard_trap` → glibc `siglongjmp`, bounded from libc's machine code with the reviewed facts below. |

### Reviewed facts

The interpretation cannot derive three facts in glibc's `siglongjmp`. Each is recorded in `REVIEWED` for the libc build `d320029a…`; in any other build the edge stays unresolved and the profile is rejected.

1. **`0x3e30d`, not taken.** The branch to `sigprocmask` runs only if the jump buffer saved the signal mask. `al_guard_run` arms its landing with `sigsetjmp(landing, 0)`, and that landing is the only buffer the closure jumps to.
2. **`0x96a89`, dead call.** `__pthread_cleanup_upto` calls the cancellation cleanup handlers of the frames the jump discards. Those frames are cell code (no libc access) and services of this closure. The checker verifies that the closure reaches none of the cleanup-registration entry points (`CLEANUP`).
3. **`0x3e44c`, nonlocal exit.** `__longjmp` loads the `%rsp` of the landing frame, which is shallower than every running service. Nothing below the current `%rsp` is used afterwards.

### Sanitizer profiles

A sanitizer build is qualified by the same checker against the same limits, with no reviewed fact of its own. Two things would make its closure unboundable: the instrumentation (checks that call into the sanitizer runtime's reporting) and the runtime's interceptors of `mmap`, `munmap`, `siglongjmp` and `_exit`, which call the real function through a pointer. So, in a sanitizer build only:

- The host links its own copy of the runtime, compiled with `AL_SANITIZED_SERVICES` (`include/agentlang_native.h`). The closure's functions carry `AL_SERVICE` (`no_sanitize("address", "undefined")`); the allocator (`arena.c`, `domain.c`, with the inline helpers of `agentlang_rt.h` it instantiates) and `services.c` are compiled with `-fno-sanitize=all`. The rest of the host stays instrumented, and the unit tests keep linking the fully instrumented archive.
- The guard arms and takes its landing with `__builtin_setjmp`/`__builtin_longjmp` (the mask is not saved, as with `sigsetjmp(landing, 0)`). The checker accepts the resulting load of `%rsp` only inside `al_guard_trap` and `al_guard_stack_smash` of the executable (`LANDING_JUMPS`, kept out of line): the landing frame of `al_guard_run` is shallower than every running service, the argument of reviewed fact 3.
- Domain blocks are mapped with `syscall(SYS_mmap, …)`/`syscall(SYS_munmap, …)`, which the sanitizer runtimes do not intercept, and `__stack_chk_fail` exits with `_Exit`, the same libc code as `_exit`.
- `services.c` is linked and exported as in the release host, so bundles and the host bind `memcpy`, `memmove`, `memset`, `memcmp` and `__stack_chk_fail` to it rather than to the interceptors.
- The dispatcher must not call a sanitizer runtime (`SANITIZER`): such a call (`__asan_handle_no_return` before the trap of its stack check) would run on the cell stack outside every bound. `al_guard_run` is therefore uninstrumented too.

A release build expands every one of these macros to the plain libc spelling, so its machine code and build ID are unchanged. What the sanitizers do not see in this profile is the closure itself: allocator, providers, guard entry and exit, and the compiler services. Those are covered by the instrumented unit tests.

### What the record does not cover

- **Identity, not integrity.** A build ID identifies a build; it does not detect tampering. The executable, its record and the system libraries are trusted like any installed binary.
- **Stack addresses in other registers.** Only `%rsp` and the frame pointer are tracked. A stack address that the code puts in another register (`mov %rsp,%rdi`, or `lea d(%rsp),%rdi` to pass a local to a callee) is checked only where a `lea` computes it. Accesses through that register are not checked.
- **Signals on the cell thread.** Every signal with a handler is either blocked (`SIGINT`/`SIGTERM`) or delivered on the alternate stack (`SA_ONSTACK`, the guard's tier-2 backstop), so no signal frame lands on the cell stack. A new handler must keep that property.
- **Other platforms and other instrumentation.** These need their own proof. The fixture executable `build/tests/fixture-host` skips admission. It is a native test harness only, used by `make test` where no profile is admitted; never point the CLI or E2E acceptance at it.
