//! expect: UNSPECIFIED Which phase and diagnostic reject a non-C extern ABI string?
extern "Rust" fn al_clock_now_ns() caps [clock] -> u64;
