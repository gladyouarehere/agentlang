// Adapt one upstream C++ benchmark or one separately compiled Rust kernel to bench_host.
#include <algorithm>
#include <array>
#include <new>
extern "C" {
#include "bench_ref.h"
}

#if defined(AWFY_RUST)
extern "C" uint64_t awfy_kernel(uint32_t size);
#elif defined(AWFY_SIEVE)
#include "sieve.h"
using Workload = Sieve;
#elif defined(AWFY_QUEENS)
#include "queens.h"
using Workload = Queens;
#elif defined(AWFY_MANDELBROT)
#include "mandelbrot.h"
using Workload = Mandelbrot;
#endif

struct State {
    uint64_t checksum;
    uint32_t size;
#ifndef AWFY_RUST
    Workload workload;
#endif
};

static void init(void *memory) {
    State *s = new (memory) State{};
    s->size = AWFY_SIZE;
}

static void step(void *memory, double) {
    State *s = static_cast<State *>(memory);
#if defined(AWFY_RUST)
    s->checksum = awfy_kernel(s->size);
#elif defined(AWFY_SIEVE)
    s->checksum = std::any_cast<int32_t>(s->workload.benchmark());
#elif defined(AWFY_QUEENS)
    s->checksum = std::any_cast<bool>(s->workload.benchmark());
#elif defined(AWFY_MANDELBROT)
    // The upstream public entry verifies its private numeric result for this image size.
    s->checksum = s->workload.inner_benchmark_loop(s->size) ? AWFY_EXPECTED : UINT64_MAX;
#endif
}

static uint64_t result(const void *memory) { return static_cast<const State *>(memory)->checksum; }

extern "C" const bench_ref_t *bench_ref_describe() {
    static const bench_ref_t ref = {"awfy", sizeof(State), init, step, BENCH_RESULT_U64, result, nullptr};
    return &ref;
}
