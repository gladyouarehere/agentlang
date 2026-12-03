//! expect: ok
extern "C" fn al_sqrt_f64(x: f64) -> f64;
extern "C" fn al_clock_now_ns() caps [clock] -> u64;
extern "C" fn al_log_str(in msg: str,) caps [log,] -> void;
