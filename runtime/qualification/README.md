# Native-service stack qualification (DESIGN §§6, 7.4 / A28)

**No production host profile is admitted.** `agentlang-host <cell.so>` exits 1 with `E_TARGET_UNSUPPORTED` (`details.reason = native_stack_unqualified`) before loading a DSO, creating a socket, starting a cell thread, or running an extension. `--print-platform` still works. The rejection is not a statement that 256 KiB was exceeded: a finite upper bound was not established. A larger pthread stack, a small `.su` frame, or a successful stress test cannot establish it.

## Reproduce the decision

From the repository root on x86-64 Linux, with Python 3, GNU make/binutils, `ldd`, GCC and Clang:

```sh
LC_ALL=C python3 runtime/qualification/check.py > host-stack.json
# Exit 1: at least one profile is unsupported. Inspect the evidence, not just the status.
jq 'map_values({code, error, host_build_id, bind_now, paths_bytes})' host-stack.json
jq '."gcc-release".reachable.al_log_str' host-stack.json
```

The script makes four clean builds of the **production** executable, not the fixture host. It records compiler, target, every compilation/link command, ELF and loaded library build IDs, `DF_BIND_NOW`, and the closure of native calls down to the first unreviewed target. Run on a trusted build machine (the inspection executes `ldd` and `--print-platform`). `error` means the inspection itself failed, not a measured rejection. The script does not change admission.

`paths_bytes` is per entry, not a sum of unrelated paths. The checker joins the `.su` from each actual object to the final executable's disassembly. It can bound simple static functions with direct calls/jumps and no explicit or implicit stack manipulation other than call/return. It charges the compiler frame plus 128 B red zone and 16 B call/alignment allowance at **every** level, taking the maximum child. A cycle, unrecognized instruction, missing callee, indirect transfer, or unreviewed dynamic frame yields `null`, never zero. In particular a PLT symbol name or a DSO build ID alone is not a bound for the selected machine code. Rejection needs only one unresolved reachable service; it does not require guessing what lies beyond it.

## Linked profiles inspected

SysV AMD64, glibc 2.44, GCC 16.2.1 / Clang 23.1.3. Release: strict C17, `-O2 -pthread`. Instrumented: same baseline plus `-fsanitize=address,undefined -fno-omit-frame-pointer -g -O1`. All hosts bind their own PLT eagerly with `-Wl,-z,now`; bundle loading separately uses `RTLD_NOW`. This removes lazy binding of the host's imports, not arbitrary libc/provider call edges.

| Profile | Example final host build ID | `al_guard_run` own frame | `al_log_str` own frame | Whole host vs H = 262144 B |
|---|---|---:|---:|---|
| GCC release | `17324817b1127cb57d00d6b2e93c98ad65b5290b` | 432 B | 8 B | Unsupported |
| Clang release | `9c538a0cce28ddac855217c3c8481651a0afb124` | 360 B | 0 B | Unsupported |
| GCC ASan+UBSan | `89c0e0affb383dcfbd2ec7732b474dd476dce38b` | 576 B | 160 B | Unsupported |
| Clang ASan+UBSan | `a82a2214cfd84ecbf324760b7a1fe831f102e4f6` | 696 B | 40 B | Unsupported |

Common dependencies: libc `d320029ad1a23be2f4bce117fd321cbd23a2014b`, libm `0bfcc0196d8a6c5c136f692de4532583239a5dae`, loader `c609e8ec75de304410d3c69f79d96c7bd4d4fdf8`. GCC instrumented: libasan `b8a4241051a1621937fdc46e867ba7ecb56d96ea`, libubsan `92c7a5e3280fcfa1e0425bbd4b31f0ac22cb02ca`. Clang's statically linked compiler-rt is part of the host build ID. The JSON includes the other loaded libraries. Build IDs are evidence for these builds, **not an allow-list**.

## Service paths and reasons

| Entry on the cell thread | Final path or missing proof |
|---|---|
| Guard dispatch → first checked wrapper | `al_guard_run` sets the landing point, samples the dispatcher, then calls `call_entry` and the descriptor's init, step, invariant, migrate or destroy wrapper. This edge must fit F to the wrapper's **sample**, not just to its entry address. The scan conservatively includes the whole dispatcher, including recovery after cell return. |
| Stack-check failure, trap, safepoint | Inline `al_stack_check` calls `ctx->api->trap`; `al_guard_safepoint` can call the same `al_guard_trap`. The final edge reaches `siglongjmp` (or its sanitizer interceptor). Bounding just the libc leaf on an execution without cleanup is insufficient. |
| Arena init / free slot | `api_arena_init → al_arena_init_in`, `api_arena_free → al_arena_free_in`. Bounds for **each** release path: GCC 304 B, Clang 288 B. Freeing a slot does not free its backing allocation. Sanitized paths require separate review. |
| Arena destroy / allocate / clone shape | `al_arena_destroy_in → al_domain_free`; growth/shape copy through `copy_storage → al_domain_alloc → al_domain_realloc`; copies and cleanup reach allocator, memory functions or the OOM trap. No bound for the full selected libc or instrumented allocator. |
| Clock | `al_clock_now_ns → clock_gettime`, including libc/vDSO selection and the trap on failure. The binary's eager binding does not pin the vDSO implementation across kernels. |
| Log `str`, `i64`, `f64` | Both release binaries tail-jump through writable `log_sink`. GCC instrumentation calls indirectly; Clang instrumentation checks the function type and jumps indirectly. Even fixing the sink to `stderr_sink` leaves `flockfile/fwrite/fputc/funlockfile`; numeric providers also call `snprintf`. An unchecked callback cannot be assumed bounded or non-reentrant. |
| `sqrt`, `floor`, `ceil` × `f32`, `f64` | Compiler- and input-dependent inline and libm paths. For example `al_sqrt_f32` can call `sqrtf@plt`; Clang release also delegates `floorf` and `ceilf`. A common fast-path instruction is not proof of the fallback. |
| Direct compiler services | `memcpy`, `memmove`, `memset`, `memcmp`, `__stack_chk_fail` are allowed imports of generated objects. Need selected libc/IFUNC implementations and failure paths, not a bound on the PLT entry. |
| Instrumentation | ASan stack allocation, access reports, non-return hooks/interceptors and UBSan handlers appear in service bodies; they are callees, not part of the source frame size. Neither sanitizer results nor bounds transfer between profiles. |

The RPC thread's JSON formatting, watchdog thread and pre-entry bundle verification are not cell-stack service paths. `tests/test_guard.c` checks actual mapping and reserve behavior; it does not qualify H. The production refusal precedes cell-thread creation, so no artificial stack-size flag is needed to exercise it.

## Admission and integration tests

`profile.c` records the lack of a finite reviewed bound. There is no runtime override. Do **not** substitute a finite global number: the first positive admission must match the actual host, providers, loaded library versions and dispatch/IFUNC choices, and reject mismatches (tk-53b022). Checking the generated object's F in the compiler does not discharge H.

`make -C runtime test` tests production refusal on a valid fixture and production `--print-platform`. It also builds `build/tests/fixture-host` for the pre-existing RPC behavior tests, with the same runtime services and guard. This executable omits production profile admission and is **only a native test harness**, not a supported host. Do not distribute it or point CLI/E2E acceptance at it. A positive production live-cell test requires an admitted profile.
