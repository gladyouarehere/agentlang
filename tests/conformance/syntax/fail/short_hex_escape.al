//! expect: E_LEX_BAD_ESCAPE @ 2:9
extern "\xA" fn al_clock_now_ns() caps [clock] -> u64;
