# Cross-language kernel benchmarks

These are three workloads from [Are We Fast Yet? at the measured revision](https://github.com/smarr/are-we-fast-yet/tree/715573ac44d59a449eea593ceb3709fcb6b0cbf1). The C++ and Python kernels come from that checkout. The agentlang and Rust ports, their adapter and the [source notices](AWFY-LICENSE.md) are in this directory.

| One measured invocation | Input | Verified result |
|---|---|---:|
| Sieve of Eratosthenes | 5,000 flags, mark multiples starting at twice each prime | 669 primes |
| Eight queens | Ten fresh boards, row-ordered backtracking to the first solution | All ten solved |
| Mandelbrot | 130 × 130 pixels, up to 50 iterations per point, pad each final byte | Byte sum 232,154 |

## Reference run

Median microseconds per complete invocation on 6 December 2026. CPU 5 of an Intel Core Ultra 7 255H was pinned throughout. The laptop reported AC power, the `low-power` platform profile, the `powersave` governor and the `power` energy preference before and after timing. The agentlang candidate was `41e410e`, with GCC/G++ 16.2.1, Rust 1.100.1 and CPython 3.14.10. The full record includes all 96 samples, execution order, source digests and compiler settings. [Raw measurements](reference-run.json)

| Workload | agentlang | C++ | Rust | Python | agentlang time / C++ time |
|---|---:|---:|---:|---:|---:|
| Sieve | 12.38 | 8.60 | 11.27 | 792.13 | 1.44× |
| Queens | 17.57 | 12.63 | 12.33 | 924.46 | 1.39× |
| Mandelbrot | 3,024.26 | 2,999.10 | 2,984.54 | 80,939.96 | 1.01× |

The largest relative gaps to C++ in this run were Sieve and Queens. The Mandelbrot medians for the three native implementations were within 1.4% of one another. Each row describes its named workload and machine profile.

## Reproduce the comparison

Run from the repository root on Linux with GCC, G++, Rust, Python and Git installed. Select a CPU in the current process's affinity mask.

```sh
git clone https://github.com/smarr/are-we-fast-yet.git /tmp/are-we-fast-yet
git -C /tmp/are-we-fast-yet checkout --detach 715573ac44d59a449eea593ceb3709fcb6b0cbf1
cargo build --manifest-path compiler/Cargo.toml --release --locked -p al-cli --bin agentlang
python3 -IB bench/cross-language/run.py /tmp/are-we-fast-yet --cpu 5 > run.json
```

The runner builds before timing and rotates the four languages over eight rounds. Every sample starts a fresh process, validates one invocation and warms up three more. It then measures the elapsed time for a batch of 256 sieves, 32 sets of ten queen solves or eight images. Startup, compilation, loading and the first validation fall outside the timer. The result is checked again after the batch. For C++ Mandelbrot, the upstream public method checks the numeric checksum internally.

The agentlang measurement includes its guarded cell entry, bounds checks, overflow checks and safepoints. C++ and Rust use direct reference callbacks in the same native harness. Python runs its upstream implementation on CPython. GCC and G++ use `-O2` and disable floating-point contraction. Rust uses `-C opt-level=2`. Queens uses inline boards in agentlang and Rust, heap arrays in upstream C++, and lists in Python. Rust's board passes through `black_box` so all ten searches run.
